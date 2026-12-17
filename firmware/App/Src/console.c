#include "console.h"
#include "storage_work.h"
#include "measurements.h"
#include "platform_perf.h"
#include "platform_uart.h"

#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

typedef enum {
    STREAM_NONE,
    STREAM_FILE,
    STREAM_DIRECTORY,
    STREAM_SNAPSHOT_WAIT,
    STREAM_SNAPSHOT_PREVIEW
} stream_t;

static storage_result_t *storage_status;
static inspection_t *inspection;
static bool (*flash_ready)(void);
static bool (*set_gate)(uint16_t);
static bool (*set_calibration_light)(uint8_t);
static char current_dir[STORAGE_PATH_CAPACITY];
static _Atomic stream_t stream;
static atomic_bool storage_reserved, app_pending;
static void (*wait_for_app)(void);
static void (*wake_console)(void);
static void (*app_operation)(void *);
static void *app_argument;
static bool capture_reply;
static char pending_reply[512];
static size_t pending_reply_bytes;
static _Atomic(const char *) tx_failure;
static bool listed_entry;
static bool file_at_line_start;
static bool format_pending;
static inspection_frame_t snapshot;
static unsigned snapshot_columns, snapshot_rows, snapshot_row;

enum { SNAPSHOT_MAX_COLUMNS = 40, SNAPSHOT_MAX_ROWS = 20 };

static void log_transmit_failure(const char *check)
{
    printf("[USART2 TX] status=ERROR check=%s\r\n", check);
    fflush(stdout);
}

static void report_transmit_failure(const char *check)
{
    if (wait_for_app == NULL) { log_transmit_failure(check); }
    else { atomic_store(&tx_failure, check); }
}

static bool write_reply(const char *message)
{
    if (!capture_reply) { return platform_uart_write(message); }
    const size_t size = strlen(message);
    if (size > sizeof(pending_reply) - pending_reply_bytes) { return false; }
    memcpy(pending_reply + pending_reply_bytes, message, size);
    pending_reply_bytes += size;
    return true;
}

static void reply(const char *message)
{
    if (!write_reply(message)) { report_transmit_failure("console_reply"); }
}

static bool call_app(void (*operation)(void *), void *argument)
{
    if (wait_for_app == NULL)
    {
        operation(argument);
        return true;
    }
    app_operation = operation;
    app_argument = argument;
    atomic_store(&app_pending, true);
    while (atomic_load(&app_pending)) { wait_for_app(); }
    if (pending_reply_bytes == 0U || platform_uart_write_bytes(pending_reply, pending_reply_bytes)) { return true; }
    report_transmit_failure("console_reply");
    return false;
}

static void show_prompt(void)
{
    const char *name = inspection->services->simulation ? "verifeye-sim" : "verifeye";
    char line[STORAGE_PATH_CAPACITY + sizeof("verifeye-sim:$ ")];
    (void)snprintf(line, sizeof(line), "%s:%s$ ", name, current_dir);
    reply(line);
}

static void result(const char *command, storage_result_t status)
{
    if (status == STORAGE_OK) { return; }

    char line[96];
    (void)snprintf(line, sizeof(line), "%s: %s\r\n", command, storage_result_text(status));
    reply(line);
}

static char *take_word(char **input)
{
    char *word = *input + strspn(*input, " \t");
    char *end = word + strcspn(word, " \t");
    if (*end != '\0') { *end++ = '\0'; }
    *input = end + strspn(end, " \t");
    return word;
}

static bool resolve_path(const char *path, char out[STORAGE_PATH_CAPACITY])
{
    strcpy(out, *path == '/' ? "/" : current_dir);
    size_t used = strlen(out);
    while (*(path += strspn(path, "/")) != '\0')
    {
        size_t length = strcspn(path, "/");
        if (length == 2U && path[0] == '.' && path[1] == '.')
        {
            char *last = strrchr(out, '/');
            used = last == out ? 1U : (size_t)(last - out);
            out[used] = '\0';
        }
        else if (!(length == 1U && path[0] == '.'))
        {
            size_t delimiter = used > 1U ? 1U : 0U;
            if (length >= STORAGE_NAME_CAPACITY || used + delimiter + length >= STORAGE_PATH_CAPACITY)
            {
                return false;
            }
            if (delimiter != 0U) { out[used++] = '/'; }
            memcpy(out + used, path, length);
            used += length;
            out[used] = '\0';
        }
        path += length;
    }
    return true;
}

static bool read_path(char *arguments, const char *default_path,
                      char path[STORAGE_PATH_CAPACITY])
{
    const char *word = take_word(&arguments);
    if (*arguments != '\0') { return false; }
    if (*word == '\0') { word = default_path; }
    return word != NULL && resolve_path(word, path);
}

static void list_directory(const char *path)
{
    storage_result_t status = platform_storage_dir_open(path);
    if (status != STORAGE_OK) { result("ls", status); return; }
    stream = STREAM_DIRECTORY;
    listed_entry = false;
}

static void open_file(const char *path)
{
    storage_result_t status = platform_storage_open(path, STORAGE_READ);
    if (status != STORAGE_OK) { result("cat", status); return; }
    stream = STREAM_FILE;
    file_at_line_start = true;
}

static void stream_file(void)
{
    uint8_t bytes[128];
    size_t count = 0U;
    storage_result_t status = platform_storage_read(bytes, sizeof(bytes), &count);
    if (status == STORAGE_OK && count > 0U)
    {
        if (platform_uart_write_bytes(bytes, count))
        {
            file_at_line_start = bytes[count - 1U] == '\n';
            return;
        }
        status = STORAGE_IO;
    }
    storage_result_t closed = platform_storage_close();
    stream = STREAM_NONE;
    if (status == STORAGE_OK) { status = closed; }
    if (!file_at_line_start) { reply("\r\n"); }
    if (status != STORAGE_OK) { result("cat", status); }
}

static void stream_directory(void)
{
    storage_entry_t entry;
    bool end = false;
    storage_result_t status = platform_storage_dir_next(&entry, &end);
    if (status == STORAGE_OK && !end)
    {
        if (strcmp(entry.name, ".") == 0 || strcmp(entry.name, "..") == 0) { return; }

        char line[STORAGE_NAME_CAPACITY + 24U];
        if (entry.directory)
        {
            (void)snprintf(line, sizeof(line), "%s/\r\n", entry.name);
        }
        else
        {
            (void)snprintf(line, sizeof(line), "%s (%" PRIu32 " bytes)\r\n", entry.name, entry.size);
        }
        if (platform_uart_write(line))
        {
            listed_entry = true;
            return;
        }
        status = STORAGE_IO;
    }
    storage_result_t closed = platform_storage_dir_close();
    stream = STREAM_NONE;
    if (status == STORAGE_OK) { status = closed; }
    if (status == STORAGE_OK && !listed_entry) { reply("(empty)\r\n"); }
    if (status != STORAGE_OK) { result("ls", status); }
}

static void finish_snapshot(const char *error)
{
    const inspection_result_t released = inspection->services->frame_release(snapshot.sequence);
    stream = STREAM_NONE;
    if (released != INS_OK) { reply("snap: RELEASE_ERROR\r\n"); }
    else if (error != NULL) { reply(error); }
}

static void close_snapshot(void *argument)
{
    (void)argument;
    finish_snapshot(NULL);
}

static void start_snapshot_preview(void *argument)
{
    (void)argument;
    inspection_result_t status = inspection->services->frame_get(&snapshot);
    if (status == INS_BUSY || status == INS_NOT_READY) { return; }
    if (status != INS_OK)
    {
        stream = STREAM_NONE;
        reply(status == INS_TIMEOUT ? "snap: TIMEOUT\r\n" : "snap: CAPTURE_ERROR\r\n");
        return;
    }
    if (!inspection_frame_valid(&snapshot, inspection->services->simulation))
    {
        finish_snapshot("snap: INVALID_FRAME\r\n");
        return;
    }

    snapshot_columns = snapshot.width < SNAPSHOT_MAX_COLUMNS ? snapshot.width : SNAPSHOT_MAX_COLUMNS;
    const unsigned rows = ((unsigned)snapshot.height * snapshot_columns + snapshot.width) /
                          (2U * snapshot.width);
    snapshot_rows = rows > SNAPSHOT_MAX_ROWS ? SNAPSHOT_MAX_ROWS : rows;
    if (snapshot_rows == 0U) { snapshot_rows = 1U; }
    snapshot_row = 0U;

    char header[48];
    (void)snprintf(header, sizeof(header), "snap: %u x %u RGB565%s\r\n",
                   (unsigned)snapshot.width, (unsigned)snapshot.height,
                   snapshot.synthetic ? " SIMULATED" : "");
    if (!write_reply(header))
    {
        report_transmit_failure("snap_header");
        finish_snapshot(NULL);
        return;
    }
    stream = STREAM_SNAPSHOT_PREVIEW;
}

static char snapshot_character(const uint8_t *pixel)
{
    static const char levels[] = " .:-=+*#%@";
    const unsigned rgb565 = pixel[0] | ((unsigned)pixel[1] << 8);
    const unsigned red = ((rgb565 >> 11) * 255U) / 31U;
    const unsigned green = (((rgb565 >> 5) & 63U) * 255U) / 63U;
    const unsigned blue = ((rgb565 & 31U) * 255U) / 31U;
    const unsigned luminance = 77U * red + 150U * green + 29U * blue;
    return levels[(luminance * (sizeof(levels) - 2U)) / (256U * 255U)];
}

static void stream_snapshot_row(void)
{
    char line[SNAPSHOT_MAX_COLUMNS + 3U];
    const unsigned y = ((2U * snapshot_row + 1U) * snapshot.height) / (2U * snapshot_rows);
    const uint8_t *pixels = snapshot.pixels + (size_t)y * snapshot.stride;
    for (unsigned column = 0; column < snapshot_columns; ++column)
    {
        const unsigned x = ((2U * column + 1U) * snapshot.width) / (2U * snapshot_columns);
        line[column] = snapshot_character(pixels + 2U * x);
    }
    memcpy(line + snapshot_columns, "\r\n", 3U);
    if (!platform_uart_write(line))
    {
        report_transmit_failure("snap_preview");
        (void)call_app(close_snapshot, NULL);
    }
    else if (++snapshot_row == snapshot_rows) { (void)call_app(close_snapshot, NULL); }
}

static bool internal_path(const char *path)
{
    return strcmp(path, "/defects/.pending") == 0 ||
           strcmp(path, "/defects/.sim-pending") == 0 ||
           strcmp(path, STORAGE_SETTINGS_PATH) == 0 ||
           strcmp(path, STORAGE_PENDING_SETTINGS_PATH) == 0;
}

static void command_path(const char *command, char *args)
{
    char path[STORAGE_PATH_CAPACITY];
    const bool list = strcmp(command, "ls") == 0;
    const bool change = strcmp(command, "cd") == 0;
    if (!read_path(args, list ? "." : change ? "/" : NULL, path))
    {
        if (strcmp(command, "cat") == 0 && *args == '\0') { reply("Usage: cat <path>\r\n"); }
        else { result(command, STORAGE_INVALID); }
        return;
    }
    if (list) { list_directory(path); }
    else if (change)
    {
        storage_result_t status = platform_storage_dir_open(path);
        if (status == STORAGE_OK) { status = platform_storage_dir_close(); }
        if (status == STORAGE_OK) { strcpy(current_dir, path); }
        result("cd", status);
    }
    else if (strcmp(command, "cat") == 0) { open_file(path); }
    else { result("mkdir", internal_path(path) ? STORAGE_INVALID : platform_storage_mkdir(path)); }
}

static void command_write(const char *command, char *args)
{
    const char *target = take_word(&args);
    char path[STORAGE_PATH_CAPACITY];
    if (*target == '\0' || *args == '\0')
    {
        reply(strcmp(command, "write") == 0 ? "Usage: write <path> <text>\r\n" :
                                               "Usage: append <path> <text>\r\n");
    }
    else if (!resolve_path(target, path) || internal_path(path)) { result(command, STORAGE_INVALID); }
    else
    {
        result(command, strcmp(command, "write") == 0
                        ? storage_write_text(path, args) : storage_append_text(path, args));
    }
}

static void command_move(char *args)
{
    char from[STORAGE_PATH_CAPACITY], to[STORAGE_PATH_CAPACITY];
    const char *first = take_word(&args);
    if (*first == '\0' || !resolve_path(first, from) || !read_path(args, NULL, to))
    {
        reply("Usage: mv <file> <new-path>\r\n");
        return;
    }
    result("mv", internal_path(from) || internal_path(to) ? STORAGE_INVALID :
                 platform_storage_publish_file(from, to));
}

static void command_remove(const char *command, char *args)
{
    const bool directory = strcmp(command, "rmdir") == 0;
    char path[STORAGE_PATH_CAPACITY];
    if (strcmp(take_word(&args), "confirm") != 0 || !read_path(args, NULL, path))
    {
        reply(directory ? "Usage: rmdir confirm <empty-directory>\r\n" :
                          "Usage: rm confirm <file>\r\n");
        return;
    }

    size_t length = strlen(path);
    const bool protected_dir = directory &&
        (strcmp(path, "/") == 0 || strcmp(path, "/logs") == 0 || strcmp(path, "/defects") == 0 ||
         (strncmp(current_dir, path, length) == 0 &&
          (current_dir[length] == '\0' || current_dir[length] == '/')));
    if (internal_path(path) || protected_dir)
    {
        result(command, STORAGE_INVALID);
        return;
    }
    result(command, directory ? platform_storage_remove_empty_dir(path) :
                                platform_storage_remove_file(path));
}

static bool command_format(char *args, bool armed, storage_result_t *status)
{
    if (*args == '\0')
    {
        format_pending = platform_uart_write(
            "WARNING: formatting replaces all LittleFS files. Send: format confirm\r\n");
        return false;
    }
    if (!armed || strcmp(take_word(&args), "confirm") != 0 || *args != '\0')
    {
        reply("ERR format: send format, then format confirm\r\n");
        return false;
    }
    *status = flash_ready() ? storage_reformat() : STORAGE_IO;
    if (*status == STORAGE_OK) { strcpy(current_dir, "/"); }
    result("LittleFS format", *status);
    return true;
}

static bool parse_number(const char *word, unsigned maximum, unsigned *out)
{
    if (*word == '\0') { return false; }

    unsigned value = 0U;
    for (; *word != '\0'; ++word)
    {
        if (*word < '0' || *word > '9') { return false; }
        value = value * 10U + (unsigned)(*word - '0');
        if (value > maximum) { return false; }
    }
    *out = value;
    return true;
}

static bool can_edit_settings(void)
{
    return !inspection->automatic && inspection->state == INS_IDLE && inspection_quiescent(inspection);
}

static void command_tune(char *args)
{
    static const char usage[] =
        "Usage: tune\r\n"
        "       tune <gate_hold|motor_settle|motor_release|light_settle|jam_timeout|beam_confirm> <ms>\r\n"
        "       tune jam_retry <0|1>\r\n"
        "       tune beam <block_adc> <clear_adc> [high|low]\r\n"
        "       tune save\r\n"
        "       tune angles <pass_deg> <reject_deg> <idle_deg>\r\n";
    const char *setting = take_word(&args);
    inspection_config_t config = inspection->config;

    if (*setting != '\0')
    {
        if (!can_edit_settings())
        {
            reply("tune: requires IDLE in MANUAL\r\n");
            return;
        }
        if (strcmp(setting, "angles") == 0)
        {
            unsigned pass, reject, idle;
            if (!parse_number(take_word(&args), UINT16_MAX, &pass) ||
                !parse_number(take_word(&args), UINT16_MAX, &reject) ||
                !parse_number(take_word(&args), UINT16_MAX, &idle) || *args != '\0')
            {
                reply(usage);
                return;
            }
            config.pass_angle = (uint16_t)pass;
            config.reject_angle = (uint16_t)reject;
            config.neutral_angle = (uint16_t)idle;
        }
        else if (strcmp(setting, "beam") == 0)
        {
            unsigned block, clear;
            if (!parse_number(take_word(&args), 4095U, &block) ||
                !parse_number(take_word(&args), 4095U, &clear))
            {
                reply(usage);
                return;
            }
            const char *polarity = take_word(&args);
            if (*args != '\0' || (*polarity != '\0' && strcmp(polarity, "high") != 0 &&
                                  strcmp(polarity, "low") != 0))
            {
                reply(usage);
                return;
            }
            config.block_threshold = (uint16_t)block;
            config.clear_threshold = (uint16_t)clear;
            if (*polarity != '\0') { config.blocked_when_low = strcmp(polarity, "low") == 0; }
            if (!inspection_beam_config_valid(&config))
            {
                reply("tune: OUT_OF_RANGE (high: block > clear; low: block < clear)\r\n");
                return;
            }
            inspection->beam_known = false;
            inspection->blocked = false;
            inspection->armed = false;
        }
        else
        {
            unsigned value;
            if (!parse_number(take_word(&args), UINT16_MAX, &value) || *args != '\0')
            {
                reply(usage);
                return;
            }
            if (strcmp(setting, "gate_hold") == 0) { config.gate_hold_ms = value; }
            else if (strcmp(setting, "motor_settle") == 0) { config.motor_settle_ms = value; }
            else if (strcmp(setting, "motor_release") == 0) { config.motor_release_ms = value; }
            else if (strcmp(setting, "light_settle") == 0) { config.settle_ms = value; }
            else if (strcmp(setting, "jam_timeout") == 0) { config.jam_timeout_ms = value; }
            else if (strcmp(setting, "beam_confirm") == 0) { config.beam_confirm_ms = value; }
            else if (strcmp(setting, "jam_retry") == 0 && value <= 1U) { config.jam_retry_enabled = value != 0U; }
            else { reply(usage); return; }
        }
        if (!inspection_motion_config_valid(&config))
        {
            reply("tune: OUT_OF_RANGE (angles 45..135, distinct pass/reject; "
                  "settle and beam_confirm <= 1000 ms; gate_hold + motor_release < jam_timeout)\r\n");
            return;
        }
        inspection->config = config;
    }

    char line[320];
    (void)snprintf(line, sizeof(line),
                   "tune: gate_hold_ms=%" PRIu32 " motor_settle_ms=%" PRIu32
                   " motor_release_ms=%" PRIu32 " light_settle_ms=%" PRIu32
                   " jam_timeout_ms=%" PRIu32 "\r\n"
                   "tune: pass_deg=%u reject_deg=%u idle_deg=%u\r\n"
                   "tune: beam_confirm_ms=%" PRIu32 " jam_retry=%u\r\n"
                   "tune: block_adc=%u clear_adc=%u blocked_when=%s\r\n",
                   config.gate_hold_ms, config.motor_settle_ms, config.motor_release_ms,
                   config.settle_ms, config.jam_timeout_ms,
                   (unsigned)config.pass_angle, (unsigned)config.reject_angle,
                   (unsigned)config.neutral_angle, config.beam_confirm_ms, (unsigned)config.jam_retry_enabled,
                   (unsigned)config.block_threshold, (unsigned)config.clear_threshold,
                   config.blocked_when_low ? "low" : "high");
    reply(line);
}

static void command_gate(char *args)
{
    const char *word = take_word(&args);
    const inspection_config_t *config = &inspection->config;
    unsigned low = config->pass_angle;
    unsigned high = config->pass_angle;
    const unsigned angles[] = {config->reject_angle, config->neutral_angle};
    for (size_t i = 0; i < sizeof(angles) / sizeof(angles[0]); ++i)
    {
        if (angles[i] < low) { low = angles[i]; }
        if (angles[i] > high) { high = angles[i]; }
    }
    unsigned angle;
    if (*args != '\0' || !parse_number(word, high, &angle) || angle < low)
    {
        char usage[40];
        (void)snprintf(usage, sizeof(usage), "Usage: gate <%u..%u>\r\n", low, high);
        reply(usage);
    }
    else if (*storage_status != STORAGE_OK || inspection->state == INS_FAULT) { reply("gate: FAULT\r\n"); }
    else if (inspection->automatic) { reply("gate: requires MANUAL\r\n"); }
    else if (inspection->beam_known && inspection->blocked) { reply("gate: BUSY\r\n"); }
    else if (!set_gate((uint16_t)angle)) { reply("gate: IO_ERROR\r\n"); }
}

static void command_snap(const char *args)
{
    if (*args != '\0') { reply("Usage: snap\r\n"); }
    else if (inspection->state == INS_FAULT) { reply("snap: FAULT\r\n"); }
    else if (inspection->automatic) { reply("snap: requires MANUAL\r\n"); }
    else if (inspection_active(inspection)) { reply("snap: BUSY\r\n"); }
    else if (!inspection->services->camera_available) { reply("snap: UNAVAILABLE\r\n"); }
    else
    {
        switch (inspection->services->capture_request())
        {
        case INS_OK: stream = STREAM_SNAPSHOT_WAIT; break;
        case INS_BUSY: reply("snap: BUSY\r\n"); break;
        case INS_NOT_READY: reply("snap: NOT_READY\r\n"); break;
        case INS_UNAVAILABLE: reply("snap: UNAVAILABLE\r\n"); break;
        default: reply("snap: CAPTURE_ERROR\r\n"); break;
        }
    }
}

static void command_light(char *args)
{
    const char *mode = take_word(&args);
    unsigned percent = 0U;
    if (*args != '\0')
    {
        reply("Usage: light <0..100|on|off>\r\n");
        return;
    }
    if (strcmp(mode, "on") == 0) { percent = 25U; }
    else if (strcmp(mode, "off") != 0 && !parse_number(mode, 100U, &percent))
    {
        reply("Usage: light <0..100|on|off>\r\n");
        return;
    }
    if (inspection->state != INS_IDLE || inspection->automatic)
    {
        reply("light: requires IDLE in MANUAL mode\r\n");
        return;
    }
    if (!set_calibration_light((uint8_t)percent)) { reply("light: IO_ERROR\r\n"); }
}

static void command_status(const char *args)
{
    if (*args != '\0')
    {
        result("status", STORAGE_INVALID);
        return;
    }

    char line[STORAGE_PATH_CAPACITY + 240U];
    (void)snprintf(line, sizeof(line),
                   "status: littlefs=%s mounted=%u read_only=%u cwd=%s\r\n"
                   "inspection=%s mode=%s error=%s raw=%u beam=%s camera=%s inference=%s motor=%s\r\n",
                   storage_result_text(*storage_status), (unsigned)platform_storage_mounted(),
                   (unsigned)platform_storage_read_only(), current_dir,
                   inspection_state_name(inspection->state), inspection->automatic ? "AUTO" : "MANUAL",
                   inspection_error_name(inspection->error), (unsigned)inspection->sensor_raw,
                   !inspection->config.sensor_calibrated ? "UNCALIBRATED" :
                   !inspection->beam_known ? "UNKNOWN" : inspection->blocked ? "BLOCKED" : "CLEAR",
                   inspection->services->simulation ? "SIMULATED" :
                       inspection->services->camera_available ? "READY" : "UNAVAILABLE",
                   inspection->services->simulation ? "SIMULATED" :
                       inspection->services->inference_available ? "READY" : "UNAVAILABLE",
                   inspection->motor_running ? "ON" : "OFF");
    reply(line);
}

static const char *metrics_status(void)
{
    if (inspection->services->simulation) { return "SIMULATED"; }
    if (!inspection->services->camera_available || !inspection->services->inference_available)
    {
        return "UNAVAILABLE";
    }
    return inspection->metrics.available ? "OK" : "EMPTY";
}

static void command_stats(char *args)
{
    if (*args != '\0')
    {
        if (strcmp(take_word(&args), "reset") != 0 || *args != '\0')
        {
            result("stats", STORAGE_INVALID);
            return;
        }
        if (measurements_active())
        {
            reply("stats: finish measurement before reset\r\n");
            return;
        }
        platform_uart_reset_stats();
        inspection->metrics = (inspection_metrics_t){0};
        return;
    }

    char line[176];
    const platform_uart_stats_t counters = platform_uart_get_stats();
    (void)snprintf(line, sizeof(line), "stats: rx_overflow=%" PRIu32 " rx_dropped=%" PRIu32
                   " rx_errors=%" PRIu32 " inspection_metrics=%s rx_queue_full=%" PRIu32 "\r\n",
                   counters.overflow_lines, counters.dropped_lines, counters.rx_errors,
                   metrics_status(), counters.queue_full_lines);
    reply(line);

    const inspection_metrics_t *metrics = &inspection->metrics;
    if (!metrics->available) { return; }
    char preprocess[11] = "NA";
    char inference[11] = "NA";
    char vsync_dma[11] = "NA";
    if (metrics->camera_timing_valid)
    {
        (void)snprintf(vsync_dma, sizeof(vsync_dma), "%" PRIu32, metrics->vsync_dma_us);
    }
    if (metrics->inference_timed)
    {
        (void)snprintf(preprocess, sizeof(preprocess), "%" PRIu32, metrics->preprocess_us);
        (void)snprintf(inference, sizeof(inference), "%" PRIu32, metrics->inference_us);
    }
    (void)snprintf(line, sizeof(line), "inspection_metrics: seq=%" PRIu32 " capture_us=%" PRIu32
                   " preprocess_us=%s inference_us=%s cycle_ms=%" PRIu32 " vsync_dma_us=%s\r\n",
                   metrics->sequence, metrics->capture_us, preprocess, inference, metrics->cycle_ms, vsync_dma);
    reply(line);
}

static void command_measure(char *args)
{
    const char *action = take_word(&args);
    if (strcmp(action, "stop") == 0 && *args == '\0')
    {
        reply(measurements_stop() ? "measure: report on USART3\r\n" : "measure: no active run\r\n");
        return;
    }
    const char *scenario = take_word(&args);
    if (strcmp(action, "start") == 0 && *args == '\0' && strlen(scenario) == 2U &&
        scenario[0] == 'S' && scenario[1] >= '1' && scenario[1] <= '3')
    {
        if (measurements_active()) { reply("measure: stop the current run first\r\n"); }
        else { reply(measurements_start(scenario[1]) ? "measure: started\r\n" : "measure: DWT unavailable\r\n"); }
        return;
    }
    reply("Usage: measure start <S1|S2|S3> | measure stop\r\n");
}

#ifdef INSPECTION_SIMULATION
static void command_simulate(const char *args)
{
    const bool pass = strcmp(args, "pass") == 0;
    if (!pass && strcmp(args, "reject") != 0)
    {
        reply("Usage: simulate <pass|reject>\r\n");
    }
    else if (inspection->state != INS_IDLE || !inspection_quiescent(inspection))
    {
        reply("simulate: requires IDLE\r\n");
    }
    else
    {
        inspection_simulate_pass(pass);
        reply(pass ? "simulated result=PASS\r\n" : "simulated result=REJECT\r\n");
    }
}
#endif

static bool has_real_inference(void)
{
    return inspection->services->inference_available && !inspection->services->simulation;
}

static void command_marker(char *args)
{
    const char *word = take_word(&args);
    unsigned marker;
    const bool disable = strcmp(word, "off") == 0;
    if (*args != '\0' || (!disable && !parse_number(word, 15U, &marker)))
    {
        reply("Usage: marker <0..15|off>\r\n");
    }
    else if (inspection->automatic || inspection->state != INS_IDLE)
    {
        reply("marker: requires IDLE in MANUAL\r\n");
    }
    else
    {
        inspection->config.allowed_markers = disable ? 0U : (uint16_t)(1U << marker);
        char line[32];
        (void)snprintf(line, sizeof(line), "marker: %s\r\n", word);
        reply(line);
    }
}

static bool uses_storage(const char *command)
{
    static const char *const commands[] = {
        "ls", "cd", "cat", "mkdir", "write", "append", "mv", "rm", "rmdir",
        "format", "storage"
    };
    for (size_t i = 0U; i < sizeof(commands) / sizeof(commands[0]); ++i)
    {
        if (strcmp(command, commands[i]) == 0) { return true; }
    }
    return false;
}

typedef struct {
    const char *name;
    char *args;
    bool format_armed;
    bool formatted;
    storage_result_t format_status;
} console_command_t;

static void dispatch_storage(void *argument)
{
    console_command_t *request = argument;
    const char *command = request->name;
    char *args = request->args;
    if (strcmp(command, "ls") == 0 || strcmp(command, "cat") == 0 ||
        strcmp(command, "cd") == 0 || strcmp(command, "mkdir") == 0)
    {
        command_path(command, args);
    }
    else if (strcmp(command, "write") == 0 || strcmp(command, "append") == 0)
    {
        command_write(command, args);
    }
    else if (strcmp(command, "mv") == 0) { command_move(args); }
    else if (strcmp(command, "rm") == 0 || strcmp(command, "rmdir") == 0) { command_remove(command, args); }
    else if (strcmp(command, "format") == 0)
    {
        request->formatted = command_format(args, request->format_armed, &request->format_status);
    }
    else if (strcmp(command, "storage") == 0 && strcmp(args, "test") == 0)
    {
        result("storage test /logs/check.txt", storage_write_check());
    }
}

static void stream_storage(void *argument)
{
    (void)argument;
    if (stream == STREAM_FILE) { stream_file(); }
    else { stream_directory(); }
}

static void query_quiescent(void *argument) { *(bool *)argument = inspection_quiescent(inspection); }

static void apply_format_status(void *argument) { *storage_status = *(const storage_result_t *)argument; }

typedef struct {
    inspection_config_t config;
    bool ready;
    storage_result_t status;
} settings_save_t;

static void capture_settings(void *argument)
{
    settings_save_t *save = argument;
    save->ready = can_edit_settings();
    if (save->ready) { save->config = inspection->config; }
}

static void write_settings(void *argument)
{
    settings_save_t *save = argument;
    save->status = storage_save_settings(&save->config);
}

static void command_save_settings(void)
{
    settings_save_t save = {0};
    atomic_store(&storage_reserved, true);
    (void)call_app(capture_settings, &save);
    if (save.ready && !storage_work_call(write_settings, &save)) { save.status = STORAGE_BUSY; }
    atomic_store(&storage_reserved, false);

    if (!save.ready) { reply("tune save: requires IDLE in MANUAL\r\n"); }
    else if (save.status == STORAGE_OK) { reply("tune save: OK\r\n"); }
    else { result("tune save", save.status); }
}

static void dispatch_app(void *argument)
{
    const console_command_t *request = argument;
    const char *command = request->name;
    char *args = request->args;
    if (!inspection_quiescent(inspection) && (strcmp(command, "gate") == 0 ||
        strcmp(command, "snap") == 0 || strcmp(command, "light") == 0))
    {
        result(command, STORAGE_BUSY);
        return;
    }
#ifdef INSPECTION_SIMULATION
    if (strcmp(command, "simulate") == 0) { command_simulate(args); }
    else
#endif
    if (strcmp(command, "marker") == 0 && has_real_inference()) { command_marker(args); }
    else if (strcmp(command, "tune") == 0) { command_tune(args); }
    else if (strcmp(command, "gate") == 0) { command_gate(args); }
    else if (strcmp(command, "light") == 0) { command_light(args); }
    else if (strcmp(command, "snap") == 0) { command_snap(args); }
    else if (strcmp(command, "status") == 0) { command_status(args); }
    else if (strcmp(command, "stats") == 0) { command_stats(args); }
    else if (strcmp(command, "measure") == 0) { command_measure(args); }
    else if (strcmp(command, "tasks") == 0 && *args == '\0')
    {
        if (measurements_active()) { reply("tasks: finish measurement first\r\n"); }
        else { reply(measurements_report_tasks() ? "tasks: report on USART3\r\n" : "tasks: unavailable\r\n"); }
    }
}

static void dispatch(char *line)
{
    const bool armed = format_pending;
    format_pending = false;
    char *args = line;
    const char *command = take_word(&args);

    if (*command == '\0') { return; }
    if (strcmp(command, "tune") == 0 && strcmp(args, "save") == 0) { command_save_settings(); }
    else if (uses_storage(command))
    {
        atomic_store(&storage_reserved, true);
        bool quiescent;
        (void)call_app(query_quiescent, &quiescent);
        console_command_t request = {.name = command, .args = args, .format_armed = armed};
        if (!quiescent || !storage_work_call(dispatch_storage, &request)) { result(command, STORAGE_BUSY); }
        if (request.formatted) { (void)call_app(apply_format_status, &request.format_status); }
        atomic_store(&storage_reserved, false);
    }
    else if (strcmp(command, "help") == 0 && *args == '\0')
    {
        reply("help | status | pwd | cd [dir] | ls [dir] | cat <file> | mkdir <dir>\r\n"
              "write <file> <text> | append <file> <text> | mv <file> <new-path>\r\n"
              "rm confirm <file> | rmdir confirm <empty-directory> | format\r\n"
              "storage test | gate <angle> | snap | stats [reset] | echo [text] | light <0..100|on|off>\r\n"
              "tune | tune <gate_hold|motor_settle|motor_release|light_settle|jam_timeout|beam_confirm> <ms>\r\n"
              "tune jam_retry <0|1>\r\n"
               "tune beam <block_adc> <clear_adc> [high|low] | tune save\r\n"
              "tune angles <pass_deg> <reject_deg> <idle_deg>\r\n"
              "measure start <S1|S2|S3> | measure stop | tasks\r\n");
#ifdef INSPECTION_SIMULATION
        reply("simulate <pass|reject>\r\n");
#endif
        if (has_real_inference()) { reply("marker <0..15|off>\r\n"); }
    }
    else if (strcmp(command, "echo") == 0)
    {
        reply(args);
        reply("\r\n");
    }
    else if (strcmp(command, "pwd") == 0 && *args == '\0')
    {
        reply(current_dir);
        reply("\r\n");
    }
    else
    {
        console_command_t request = {.name = command, .args = args};
        (void)call_app(dispatch_app, &request);
    }
}

void console_init(storage_result_t *status, inspection_t *machine,
                  bool (*is_flash_ready)(void),
                  bool (*set_gate_angle)(uint16_t), bool (*set_light)(uint8_t))
{
    storage_status = status;
    inspection = machine;
    flash_ready = is_flash_ready;
    set_gate = set_gate_angle;
    set_calibration_light = set_light;
    strcpy(current_dir, "/");
    stream = STREAM_NONE;
    atomic_store(&storage_reserved, false);
    format_pending = false;
    show_prompt();
}

bool console_busy(void)
{
    return atomic_load(&storage_reserved) || stream != STREAM_NONE;
}

bool console_snapshot_active(void)
{
    return stream == STREAM_SNAPSHOT_WAIT || stream == STREAM_SNAPSHOT_PREVIEW;
}

void console_attach_task(void (*wait)(void), void (*wake)(void))
{
    wait_for_app = wait;
    wake_console = wake;
    atomic_store(&app_pending, false);
}

void console_process_app(void)
{
    if (wait_for_app == NULL)
    {
        (void)console_process();
        return;
    }
    const char *failure = atomic_exchange(&tx_failure, NULL);
    if (failure != NULL) { log_transmit_failure(failure); }
    if (atomic_load(&app_pending))
    {
        pending_reply_bytes = 0U;
        capture_reply = true;
        app_operation(app_argument);
        capture_reply = false;
        atomic_store(&app_pending, false);
        wake_console();
    }
}

bool console_process(void)
{
    if (inspection == NULL) { return false; }
    const uint32_t start = platform_perf_cycles();
    if (stream == STREAM_FILE || stream == STREAM_DIRECTORY) { (void)storage_work_call(stream_storage, NULL); }
    else if (stream == STREAM_SNAPSHOT_WAIT)
    {
        if (!call_app(start_snapshot_preview, NULL) && stream == STREAM_SNAPSHOT_PREVIEW)
        {
            (void)call_app(close_snapshot, NULL);
        }
    }
    else if (stream == STREAM_SNAPSHOT_PREVIEW) { stream_snapshot_row(); }
    else
    {
        char line[PLATFORM_UART_LINE_CAPACITY];
        uint32_t received_at;
        if (!platform_uart_read_line(line, sizeof(line), &received_at)) { return false; }
        dispatch(line);
        if (stream == STREAM_NONE)
        {
            show_prompt();
        }
        measurements_console_done(start, stream == STREAM_NONE, received_at);
        return true;
    }

    if (stream == STREAM_NONE) { show_prompt(); }
    measurements_console_done(start, false, 0U);
    return true;
}
