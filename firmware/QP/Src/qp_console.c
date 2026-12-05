#include "qp_io_private.h"

#include "measurements.h"
#include "platform_perf.h"
#include "qp_diagnostics.h"
#include "servo.h"
#include "storage.h"

#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

enum { CONSOLE_PRIORITY = 3U, CONSOLE_QUEUE_LENGTH = 12U, CONSOLE_STACK_WORDS = 1024U };
enum { CONSOLE_POLL_MS = 10U, REQUEST_TIMEOUT_MS = 10000U, UART_TIMEOUT_MS = 200U };
enum { SNAP_COLUMNS = 40U, SNAP_ROWS = 20U, MARKER_COUNT = 16U };

typedef enum { NEXT_READY, NEXT_FILE, NEXT_DIRECTORY, NEXT_SNAPSHOT } after_tx_t;

typedef struct {
    QActive super;
    QTimeEvt progress;
    QActive *controller;
    qp_request_id_t next_id, pending_id, frame_id;
    qp_command_t command;
    qp_io_fs_op_t fs_op;
    qp_inspection_status_t status;
    qp_frame_view_t frame;
    unsigned columns, rows, row;
    uint32_t requested_ms, received_cycles, command_cycles, offset, tx_ms, stream_wait_ms;
    bool timed, format_armed, had_entry, line_start, guard_format, retry_stream;
    bool retry_due;
    char cwd[STORAGE_PATH_CAPACITY], path[STORAGE_PATH_CAPACITY];
    char label[32];
    uint8_t tx[1200];
    size_t tx_size;
    after_tx_t after;
} console_ao_t;

static console_ao_t console;
static QEvtPtr queue[CONSOLE_QUEUE_LENGTH];
static StackType_t stack[CONSOLE_STACK_WORDS];
QActive * const qp_console_ao = &console.super;

static QState console_ready(console_ao_t * const me, const QEvt * const event);
static QState console_controller(console_ao_t * const me, const QEvt * const event);
static QState console_filesystem(console_ao_t * const me, const QEvt * const event);
static QState console_transmitting(console_ao_t * const me, const QEvt * const event);

static void bytes(console_ao_t *me, const void *data, size_t count)
{
    if (count <= sizeof(me->tx) - me->tx_size) {
        memcpy(me->tx + me->tx_size, data, count);
        me->tx_size += count;
    }
}

static void output(console_ao_t *me, const char *format, ...)
{
    const size_t room = sizeof(me->tx) - me->tx_size;
    va_list args;
    va_start(args, format);
    const int len = vsnprintf((char *)me->tx + me->tx_size, room, format, args);
    va_end(args);
    if (len >= 0 && (size_t)len < room) { me->tx_size += (size_t)len; }
}

static void filesystem_error(console_ao_t *me, const char *name, storage_result_t status)
{
    if (status != STORAGE_OK) { output(me, "%s: %s\r\n", name, storage_result_text(status)); }
}

static QState transmit(console_ao_t * const me, after_tx_t after)
{
    me->after = after;
    return Q_TRAN(&console_transmitting);
}

static QState prompt(console_ao_t * const me)
{
    output(me, "verifeye:%s$ ", me->cwd);
    return transmit(me, NEXT_READY);
}

static void consume_frame(console_ao_t *me, qp_request_id_t id, qp_lease_id_t lease, qp_result_t status)
{
    qp_frame_consumed_evt_t *done = Q_NEW(qp_frame_consumed_evt_t, QP_FRAME_CONSUMED_SIG);
    done->request_id = id;
    done->lease_id = lease;
    done->result = status;
    QACTIVE_POST(me->controller, &done->super, me);
}

static void release_snapshot(console_ao_t *me, qp_result_t status)
{
    if (me->frame.lease_id == 0U) { return; }
    consume_frame(me, me->frame_id, me->frame.lease_id, status);
    me->frame = (qp_frame_view_t){0};
}

static char *word(char **input)
{
    char *first = *input + strspn(*input, " \t");
    char *end = first + strcspn(first, " \t");
    if (*end != '\0') { *end++ = '\0'; }
    *input = end + strspn(end, " \t");
    return first;
}

static bool number(const char *text, unsigned limit, unsigned *result)
{
    if (*text == '\0') { return false; }
    unsigned value = 0U;
    while (*text != '\0') {
        const unsigned digit = (unsigned)(*text++ - '0');
        if (digit > 9U || value > limit / 10U ||
            (value == limit / 10U && digit > limit % 10U)) { return false; }
        value = value * 10U + digit;
    }
    *result = value;
    return true;
}

static bool marker_mask(char *args, uint16_t *mask)
{
    const char *token = word(&args);
    if (strcmp(token, "off") == 0) {
        if (*args != '\0') { return false; }
        *mask = 0U;
        return true;
    }

    uint16_t allowed = 0U;
    for (unsigned count = 0U; count < MARKER_COUNT; ++count) {
        unsigned marker;
        if (!number(token, MARKER_COUNT - 1U, &marker)) { return false; }
        allowed |= (uint16_t)(1U << marker);
        if (*args == '\0') {
            *mask = allowed;
            return true;
        }
        token = word(&args);
    }
    return false;
}

static bool normalize(const char *cwd, const char *path, char *out)
{
    strcpy(out, *path == '/' ? "/" : cwd);
    size_t size = strlen(out);
    while (*(path += strspn(path, "/")) != '\0') {
        const size_t length = strcspn(path, "/");
        if (length == 2U && path[0] == '.' && path[1] == '.') {
            const char *last = strrchr(out, '/');
            size = last == out ? 1U : (size_t)(last - out);
            out[size] = '\0';
        } else if (!(length == 1U && path[0] == '.')) {
            const size_t delimiter = size > 1U ? 1U : 0U;
            if (length >= STORAGE_NAME_CAPACITY || size + delimiter + length >= STORAGE_PATH_CAPACITY) {
                return false;
            }
            if (delimiter != 0U) { out[size++] = '/'; }
            memcpy(out + size, path, length);
            size += length;
            out[size] = '\0';
        }
        path += length;
    }
    return true;
}

static bool private_path(const char *path)
{
    return strcmp(path, STORAGE_SETTINGS_PATH) == 0 ||
           strcmp(path, STORAGE_PENDING_SETTINGS_PATH) == 0 ||
           strcmp(path, "/defects/.pending") == 0 ||
           strcmp(path, "/defects/.sim-pending") == 0;
}

static qp_request_id_t request_id(console_ao_t *me)
{
    if (++me->next_id == 0U) { ++me->next_id; }
    me->requested_ms = platform_perf_ms();
    me->pending_id = me->next_id;
    return me->next_id;
}

static QState send_command(console_ao_t * const me, const qp_command_request_evt_t *request)
{
    qp_command_request_evt_t *event = Q_NEW_X(qp_command_request_evt_t, 2U, QP_COMMAND_REQUEST_SIG);
    if (event != NULL) {
        event->request_id = request_id(me);
        event->command = request->command;
        event->args = request->args;
        me->command = event->command;
        if (QACTIVE_POST_X(me->controller, &event->super, 2U, me)) { return Q_TRAN(&console_controller); }
    }
    qp_diag_count_drop(me->controller);
    filesystem_error(me, me->label, STORAGE_BUSY);
    return prompt(me);
}

static QState send_fs(console_ao_t * const me, qp_io_fs_op_t operation, const char *argument)
{
    qp_io_fs_request_t *request = Q_NEW_X(qp_io_fs_request_t, 1U, QP_IO_FS_REQUEST_SIG);
    if (request != NULL) {
        request->id = request_id(me);
        request->op = operation;
        request->offset = me->offset;
        strcpy(request->path, me->path);
        strcpy(request->argument, argument);
        me->fs_op = operation;
        if (QACTIVE_POST_X(qp_storage_ao, &request->super, 1U, me)) { return Q_TRAN(&console_filesystem); }
    }
    qp_diag_count_drop(qp_storage_ao);
    filesystem_error(me, me->label, STORAGE_BUSY);
    return prompt(me);
}

static void output_markers(console_ao_t *me, uint16_t mask)
{
    if (mask == 0U) {
        output(me, " off");
        return;
    }
    for (unsigned index = 0U; index < MARKER_COUNT; ++index) {
        if ((mask & (1U << index)) != 0U) { output(me, " %u", index); }
    }
}

static void print_status(console_ao_t *me, const qp_io_fs_reply_t *reply)
{
    const qp_inspection_status_t *s = &me->status;
    const char *state = inspection_state_name(s->state);
    const char *mode = s->automatic ? "AUTO" : "MANUAL";
    const char *error = inspection_error_name(s->error);
    const char *motor = s->motor_running ? "ON" : "OFF";
    const char *beam = !s->beam_calibrated ? "UNCALIBRATED" :
                       !s->beam_known ? "UNKNOWN" : s->beam_blocked ? "BLOCKED" : "CLEAR";
    const char *camera = s->simulated ? "SIMULATED" : s->camera_ready ? "READY" : "UNAVAILABLE";
    const char *inference = s->simulated ? "SIMULATED" : s->inference_ready ? "READY" : "UNAVAILABLE";
    const char *littlefs = storage_result_text(reply->health);

    if (measurements_active()) {
        output(me, "status: littlefs=%s mounted=%u read_only=%u cwd=%s\r\n"
               "inspection=%s mode=%s error=%s raw=%u beam=%s camera=%s inference=%s motor=%s\r\n",
               littlefs, (unsigned)reply->mounted, (unsigned)reply->read_only, me->cwd,
               state, mode, error, (unsigned)s->sensor_raw, beam, camera, inference, motor);
        return;
    }

    static const char separator[] = "+---------------+--------------------------+---------------------------------+\r\n";
    static const char split_separator[] = "+---------------+--------------------------+---------------+-----------------+\r\n";
    enum { WIDE_VALUE = 58 };
    output(me, "\r\nVerifEye Status\r\n%s"
           "| %-13s | %-24s | Mode %-8s | Motor %-9s |\r\n"
           "| %-13s | %-*s |\r\n"
           "| %-13s |",
           split_separator, "Inspection", state, mode, motor, "Error", WIDE_VALUE, error, "Markers");
    const size_t markers_start = me->tx_size;
    output_markers(me, s->allowed_markers);
    const int marker_padding = WIDE_VALUE + 2 - (int)(me->tx_size - markers_start);
    output(me, "%*s|\r\n%s"
           "| %-13s | %-24s | ADC %-27u |\r\n%s"
           "| %-13s | Camera %-17s | Inference %-21s |\r\n%s"
           "| %-13s | %-24s | Mounted %-5s | Read-only %-5s |\r\n",
           marker_padding, "", separator,
           "Beam sensor", beam, (unsigned)s->sensor_raw, separator,
           "Vision", camera, inference, split_separator,
           "LittleFS", littlefs, reply->mounted ? "yes" : "no", reply->read_only ? "yes" : "no");
    const size_t directory_size = strlen(me->cwd);
    for (size_t offset = 0U; offset < directory_size; offset += WIDE_VALUE) {
        output(me, "| %-13s | %-*.*s |\r\n", offset == 0U ? "Directory" : "",
               WIDE_VALUE, WIDE_VALUE, me->cwd + offset);
    }
    output(me, "%s\r\n", separator);
}

static void print_tune(console_ao_t *me, const inspection_config_t *config)
{
    output(me, "tune: gate_hold_ms=%" PRIu32 " motor_settle_ms=%" PRIu32
           " motor_release_ms=%" PRIu32 " light_settle_ms=%" PRIu32 " jam_timeout_ms=%" PRIu32 "\r\n"
           "tune: pass_deg=%u reject_deg=%u idle_deg=%u\r\n"
           "tune: beam_confirm_ms=%" PRIu32 " jam_retry=%u\r\n"
           "tune: block_adc=%u clear_adc=%u blocked_when=%s\r\n",
           config->gate_hold_ms, config->motor_settle_ms, config->motor_release_ms,
           config->settle_ms, config->jam_timeout_ms, (unsigned)config->pass_angle,
           (unsigned)config->reject_angle, (unsigned)config->neutral_angle,
           config->beam_confirm_ms, (unsigned)config->jam_retry_enabled,
           (unsigned)config->block_threshold, (unsigned)config->clear_threshold,
           config->blocked_when_low ? "low" : "high");
}

static void print_stats(console_ao_t *me, const inspection_metrics_t *metrics)
{
    const platform_uart_stats_t stats = platform_uart_get_stats();
    output(me, "stats: rx_overflow=%" PRIu32 " rx_dropped=%" PRIu32 " rx_errors=%" PRIu32
           " inspection_metrics=%s rx_queue_full=%" PRIu32 "\r\n",
           stats.overflow_lines, stats.dropped_lines, stats.rx_errors,
           metrics->available ? "OK" : "EMPTY", stats.queue_full_lines);
    if (!metrics->available) { return; }
    char prep[11] = "NA", inference[11] = "NA", dma[11] = "NA";
    if (metrics->inference_timed) {
        (void)snprintf(prep, sizeof(prep), "%" PRIu32, metrics->preprocess_us);
        (void)snprintf(inference, sizeof(inference), "%" PRIu32, metrics->inference_us);
    }
    if (metrics->camera_timing_valid) {
        (void)snprintf(dma, sizeof(dma), "%" PRIu32, metrics->vsync_dma_us);
    }
    output(me, "inspection_metrics: seq=%" PRIu32 " capture_us=%" PRIu32
           " preprocess_us=%s inference_us=%s cycle_ms=%" PRIu32 " vsync_dma_us=%s\r\n",
           metrics->sequence, metrics->capture_us, prep, inference, metrics->cycle_ms, dma);
}

static void print_qstat(console_ao_t *me)
{
    qp_queue_stat_t stats[QF_MAX_ACTIVE];
    const size_t count = qp_diag_queue_snapshot(stats, Q_DIM(stats));
    for (size_t i = 0U; i < count; ++i) {
        output(me, "QUEUE %s max_used=%u/%u dropped=%" PRIu32 "\r\n", stats[i].name,
               (unsigned)stats[i].peak, (unsigned)stats[i].capacity, stats[i].dropped);
    }
    for (unsigned i = 1U; i <= 2U; ++i) {
        output(me, "POOL %u used=%u free=%u min_free=%u\r\n", i,
               (unsigned)QF_getPoolUse((uint8_t)i), (unsigned)QF_getPoolFree((uint8_t)i),
               (unsigned)QF_getPoolMin((uint8_t)i));
    }
    const platform_uart_stats_t uart = platform_uart_get_stats();
    output(me, "LOST lines=%" PRIu32 " overflow=%" PRIu32 " rx_errors=%" PRIu32 "\r\n",
           uart.dropped_lines, uart.overflow_lines, uart.rx_errors);
}

static char shade(const uint8_t *p)
{
    static const char levels[] = " .:-=+*#%@";
    const unsigned rgb = p[0] | ((unsigned)p[1] << 8);
    const unsigned red = ((rgb >> 11) & 31U) * 255U / 31U;
    const unsigned green = ((rgb >> 5) & 63U) * 255U / 63U;
    const unsigned blue = (rgb & 31U) * 255U / 31U;
    const unsigned luma = 77U * red + 150U * green + 29U * blue;
    return levels[luma * (sizeof(levels) - 2U) / (256U * 255U)];
}

static QState snapshot_row(console_ao_t * const me)
{
    if (me->row == me->rows) {
        release_snapshot(me, QP_RESULT_OK);
        return prompt(me);
    }
    const inspection_frame_t *frame = &me->frame.frame;
    const unsigned y = (2U * me->row++ + 1U) * frame->height / (2U * me->rows);
    char line[SNAP_COLUMNS + 2U];
    for (unsigned c = 0U; c < me->columns; ++c) {
        const unsigned x = (2U * c + 1U) * frame->width / (2U * me->columns);
        line[c] = shade(frame->pixels + (size_t)y * frame->stride + x * 2U);
    }
    memcpy(line + me->columns, "\r\n", 2U);
    bytes(me, line, me->columns + 2U);
    return transmit(me, NEXT_SNAPSHOT);
}

static QState start_snapshot(console_ao_t * const me, const qp_command_reply_evt_t *reply)
{
    me->frame = reply->data.snap;
    me->frame_id = reply->request_id;
    const inspection_frame_t *f = &me->frame.frame;
    if (me->frame.lease_id == 0U || !inspection_frame_valid(f, f->synthetic)) {
        release_snapshot(me, QP_RESULT_INVALID);
        output(me, "snap: INVALID_FRAME\r\n");
        return prompt(me);
    }
    me->columns = f->width < SNAP_COLUMNS ? f->width : SNAP_COLUMNS;
    const unsigned rows = ((unsigned)f->height * me->columns + f->width) / (2U * f->width);
    me->rows = rows == 0U ? 1U : rows > SNAP_ROWS ? SNAP_ROWS : rows;
    me->row = 0U;
    output(me, "snap: %u x %u RGB565%s\r\n", (unsigned)f->width, (unsigned)f->height,
           f->synthetic ? " SIMULATED" : "");
    return transmit(me, NEXT_SNAPSHOT);
}

static bool tune_fields(char *args, qp_command_request_evt_t *request)
{
    const char *setting = word(&args);
    if (*setting == '\0') {
        request->command = QP_CMD_TUNE_GET;
        return true;
    }
    if (strcmp(setting, "save") == 0 && *args == '\0') {
        request->command = QP_CMD_TUNE_SAVE;
        return true;
    }
    request->command = QP_CMD_TUNE_SET;
    qp_tune_change_t *change = &request->args.tune;
    unsigned a, b, c;
    if (strcmp(setting, "angles") == 0) {
        if (!number(word(&args), UINT16_MAX, &a) || !number(word(&args), UINT16_MAX, &b) ||
            !number(word(&args), UINT16_MAX, &c) || *args != '\0') { return false; }
        change->field = QP_TUNE_ANGLES;
        change->value.angles.pass = (uint16_t)a;
        change->value.angles.reject = (uint16_t)b;
        change->value.angles.neutral = (uint16_t)c;
        return true;
    }
    if (strcmp(setting, "beam") == 0) {
        if (!number(word(&args), 4095U, &a) || !number(word(&args), 4095U, &b)) { return false; }
        const char *polarity = word(&args);
        if (*args != '\0' || (*polarity != '\0' && strcmp(polarity, "high") != 0 &&
                              strcmp(polarity, "low") != 0)) { return false; }
        change->field = QP_TUNE_BEAM;
        change->value.beam.block = (uint16_t)a;
        change->value.beam.clear = (uint16_t)b;
        change->value.beam.has_polarity = *polarity != '\0';
        change->value.beam.blocked_when_low = strcmp(polarity, "low") == 0;
        return true;
    }
    static const struct { const char *name; qp_tune_field_t field; } fields[] = {
        {"gate_hold", QP_TUNE_GATE_HOLD}, {"motor_settle", QP_TUNE_MOTOR_SETTLE},
        {"motor_release", QP_TUNE_MOTOR_RELEASE}, {"light_settle", QP_TUNE_LIGHT_SETTLE},
        {"jam_timeout", QP_TUNE_JAM_TIMEOUT}, {"beam_confirm", QP_TUNE_BEAM_CONFIRM},
        {"jam_retry", QP_TUNE_JAM_RETRY},
    };
    for (size_t i = 0U; i < Q_DIM(fields); ++i) {
        if (strcmp(setting, fields[i].name) == 0) {
            const unsigned limit = fields[i].field == QP_TUNE_JAM_RETRY ? 1U : UINT16_MAX;
            if (!number(word(&args), limit, &a) || *args != '\0') { return false; }
            change->field = fields[i].field;
            change->value.value = (uint16_t)a;
            return true;
        }
    }
    return false;
}

static const char tune_usage[] =
    "Usage: tune\r\n"
    "       tune <gate_hold|motor_settle|motor_release|light_settle|jam_timeout|beam_confirm> <ms>\r\n"
    "       tune jam_retry <0|1>\r\n"
    "       tune beam <block_adc> <clear_adc> [high|low]\r\n"
    "       tune save\r\n"
    "       tune angles <pass_deg> <reject_deg> <idle_deg>\r\n";

static bool fs_command(const char *name, qp_io_fs_op_t *op)
{
    static const char * const names[] = {
        [IO_FS_CD] = "cd", [IO_FS_LIST] = "ls", [IO_FS_READ] = "cat",
        [IO_FS_MKDIR] = "mkdir", [IO_FS_WRITE] = "write", [IO_FS_APPEND] = "append",
        [IO_FS_RENAME] = "mv", [IO_FS_REMOVE] = "rm", [IO_FS_RMDIR] = "rmdir",
        [IO_FS_FORMAT] = "format", [IO_FS_TEST] = "storage"
    };
    for (size_t i = IO_FS_CD; i < Q_DIM(names); ++i) {
        if (strcmp(name, names[i]) == 0) {
            *op = (qp_io_fs_op_t)i;
            return true;
        }
    }
    return false;
}

static bool protected_directory(const console_ao_t *me)
{
    const size_t n = strlen(me->path);
    return strcmp(me->path, "/") == 0 || strcmp(me->path, "/logs") == 0 ||
           strcmp(me->path, "/defects") == 0 ||
           (strncmp(me->cwd, me->path, n) == 0 && (me->cwd[n] == '/' || me->cwd[n] == '\0'));
}

static QState dispatch_fs(console_ao_t * const me, qp_io_fs_op_t op, char *args, bool armed)
{
    if (op == IO_FS_FORMAT) {
        if (*args == '\0') {
            me->format_armed = true;
            output(me, "WARNING: formatting replaces all LittleFS files. Send: format confirm\r\n");
        } else if (armed && strcmp(args, "confirm") == 0) {
            me->guard_format = true;
            return send_command(me, &(qp_command_request_evt_t){.command = QP_CMD_STATUS});
        } else { output(me, "ERR format: send format, then format confirm\r\n"); }
        return prompt(me);
    }
    if (op == IO_FS_TEST) {
        if (strcmp(args, "test") != 0) { return prompt(me); }
        strcpy(me->label, "storage test /logs/check.txt");
        return send_fs(me, op, "");
    }

    if ((op == IO_FS_REMOVE || op == IO_FS_RMDIR) && strcmp(word(&args), "confirm") != 0) {
        output(me, op == IO_FS_REMOVE ? "Usage: rm confirm <file>\r\n" :
                                       "Usage: rmdir confirm <empty-directory>\r\n");
        return prompt(me);
    }
    const char *target = word(&args);
    if (*target == '\0') {
        if (op == IO_FS_LIST) { target = "."; }
        else if (op == IO_FS_CD) { target = "/"; }
        else {
            if (op == IO_FS_READ) { output(me, "Usage: cat <path>\r\n"); }
            else { filesystem_error(me, me->label, STORAGE_INVALID); }
            return prompt(me);
        }
    }
    char destination[STORAGE_PATH_CAPACITY];
    const char *argument = "";
    bool valid = normalize(me->cwd, target, me->path) && !private_path(me->path);
    if (op == IO_FS_WRITE || op == IO_FS_APPEND) {
        if (*args == '\0') {
            output(me, "Usage: %s <file> <text>\r\n", me->label);
            return prompt(me);
        }
        argument = args;
    } else if (op == IO_FS_RENAME) {
        const char *to = word(&args);
        valid = valid && *to != '\0' && *args == '\0' &&
                normalize(me->cwd, to, destination) && !private_path(destination);
        argument = destination;
    } else { valid = valid && *args == '\0'; }
    if (!valid || (op == IO_FS_RMDIR && protected_directory(me))) {
        filesystem_error(me, me->label, STORAGE_INVALID);
        return prompt(me);
    }
    me->had_entry = false;
    me->line_start = true;
    if (op == IO_FS_READ || op == IO_FS_LIST) { me->timed = false; }
    return send_fs(me, op, argument);
}

static bool command_fields(console_ao_t *me, const char *name, char *args,
                           qp_command_request_evt_t *request)
{
    unsigned value;
    if (strcmp(name, "status") == 0) { request->command = QP_CMD_STATUS; }
    else if (strcmp(name, "snap") == 0) {
        request->command = QP_CMD_SNAP;
        me->timed = false;
    } else if (strcmp(name, "marker") == 0) {
        if (!marker_mask(args, &request->args.allowed_markers)) {
            output(me, "Usage: marker <0..15> [<0..15> ...] | marker off\r\n");
            return false;
        }
        request->command = QP_CMD_MARKER_SET;
        return true;
    } else if (strcmp(name, "tune") == 0) {
        if (tune_fields(args, request)) { return true; }
        output(me, "%s", tune_usage);
        return false;
    } else if (strcmp(name, "gate") == 0) {
        const char *position = word(&args);
        const bool on = strcmp(position, "on") == 0;
        const bool off = strcmp(position, "off") == 0;
        bool parsed = true;
        if (on || off) { value = on ? INS_GATE_ON_DEG : INS_GATE_OFF_DEG; }
        else { parsed = number(position, SERVO_MAX_ANGLE_DEG, &value); }
        if (!parsed || *args != '\0') {
            output(me, "Usage: gate <%u..%u|on|off>\r\n", SERVO_MIN_ANGLE_DEG, SERVO_MAX_ANGLE_DEG);
            return false;
        }
        request->command = QP_CMD_GATE;
        request->args.gate_angle = (uint16_t)value;
        return true;
    } else if (strcmp(name, "light") == 0) {
        const char *level = word(&args);
        if (strcmp(level, "on") == 0) { value = 25U; }
        else if (strcmp(level, "off") == 0) { value = 0U; }
        else if (!number(level, 100U, &value)) { args = "!"; }
        if (*args != '\0') {
            output(me, "Usage: light <0..100|on|off>\r\n");
            return false;
        }
        request->command = QP_CMD_LIGHT;
        request->args.light_percent = (uint8_t)value;
        return true;
    } else if (strcmp(name, "stats") == 0) {
        if (strcmp(args, "reset") == 0) {
            request->command = QP_CMD_STATS_RESET;
            return true;
        }
        request->command = QP_CMD_STATS;
    } else { return false; }
    if (*args == '\0') { return true; }
    filesystem_error(me, name, STORAGE_INVALID);
    return false;
}

static void command_measure(console_ao_t *me, char *args)
{
    const char *action = word(&args);
    if (strcmp(action, "stop") == 0 && *args == '\0') {
        output(me, measurements_stop() ? "measure: report on USART3\r\n" : "measure: no active run\r\n");
        return;
    }
    const char *scenario = word(&args);
    if (strcmp(action, "start") == 0 && *args == '\0' && strlen(scenario) == 2U &&
        scenario[0] == 'S' && scenario[1] >= '1' && scenario[1] <= '3') {
        output(me, measurements_active() ? "measure: stop the current run first\r\n" :
                   measurements_start(scenario[1]) ? "measure: started\r\n" : "measure: DWT unavailable\r\n");
    } else { output(me, "Usage: measure start <S1|S2|S3> | measure stop\r\n"); }
}

static QState dispatch(console_ao_t * const me, char *args)
{
    const bool armed = me->format_armed;
    me->format_armed = me->guard_format = me->retry_stream = false;
    me->retry_due = false;
    me->tx_size = me->offset = 0U;
    const char *name = word(&args);
    (void)snprintf(me->label, sizeof(me->label), "%s", name);
    const char *command_name = me->label;
    qp_io_fs_op_t operation;
    if (fs_command(name, &operation)) { return dispatch_fs(me, operation, args, armed); }
    if (strcmp(name, "echo") == 0) { output(me, "%s\r\n", args); }
    else if (strcmp(name, "pwd") == 0 && *args == '\0') { output(me, "%s\r\n", me->cwd); }
    else if (strcmp(name, "help") == 0 && *args == '\0') {
        output(me, "\r\nVerifEye Console\r\n"
               "\r\n[ Inspection ]\r\n"
               "  status    Inspection and storage state\r\n"
               "  snap      Camera preview\r\n"
               "  gate <%u..%u|on|off>   light <0..100|on|off>\r\n"
               "  marker <0..15> [<0..15> ...]   marker off\r\n"
               "\r\n[ LittleFS ]\r\n"
               "  pwd   cd [dir]   ls [dir]   cat <file>\r\n"
               "  mkdir <dir>   mv <path> <new-path>\r\n"
               "  write <file> <text>   append <file> <text>\r\n"
               "  rm confirm <file>   rmdir confirm <empty-dir>\r\n"
               "  storage test   format (then format confirm)\r\n"
               "\r\n[ Diagnostics ]\r\n"
               "  stats [reset]   tasks   stack   qstat\r\n"
               "  measure start <S1|S2|S3>   measure stop\r\n"
               "  help   echo [text]\r\n"
               "\r\n[ Tuning ]\r\n"
               "  tune   tune save\r\n"
               "  tune angles <pass> <reject> <idle>\r\n"
               "  tune beam <block> <clear> [high|low]\r\n"
               "  tune <gate_hold|motor_settle|motor_release|light_settle> <ms>\r\n"
               "  tune <jam_timeout|beam_confirm> <ms>   tune jam_retry <0|1>\r\n\r\n",
               SERVO_MIN_ANGLE_DEG, SERVO_MAX_ANGLE_DEG);
    } else if (strcmp(name, "measure") == 0) { command_measure(me, args); }
    else if ((strcmp(name, "tasks") == 0 || strcmp(name, "stack") == 0) && *args == '\0') {
        const char *result = measurements_active() ? "finish measurement first" :
                             measurements_report_tasks() ? "report on USART3" : "unavailable";
        output(me, "%s: %s\r\n", command_name, result);
    } else if (strcmp(name, "qstat") == 0 && *args == '\0') {
        print_qstat(me);
        return send_fs(me, IO_FS_STATUS, "");
    } else {
        qp_command_request_evt_t request = {0};
        if (command_fields(me, name, args, &request)) { return send_command(me, &request); }
    }
    return prompt(me);
}

static QState command_reply(console_ao_t * const me, const qp_command_reply_evt_t *reply)
{
    if (reply->result != QP_RESULT_OK) {
        if (reply->command == QP_CMD_TUNE_SAVE && reply->storage_result != STORAGE_OK) {
            filesystem_error(me, "tune save", reply->storage_result);
        } else if (reply->result == QP_RESULT_DENIED) {
            output(me, "%s: requires IDLE in MANUAL\r\n",
                   reply->command == QP_CMD_TUNE_SAVE ? "tune save" : me->label);
        } else if (reply->command == QP_CMD_STATS_RESET && reply->result == QP_RESULT_BUSY) {
            output(me, "stats: finish measurement before reset\r\n");
        } else {
            static const char * const errors[] = {
                [QP_RESULT_BUSY] = "BUSY", [QP_RESULT_INVALID] = "OUT_OF_RANGE",
                [QP_RESULT_UNAVAILABLE] = "UNAVAILABLE", [QP_RESULT_IO] = "IO_ERROR",
                [QP_RESULT_TIMEOUT] = "TIMEOUT", [QP_RESULT_CANCELED] = "CANCELED",
            };
            const size_t code = (size_t)reply->result;
            output(me, "%s: %s\r\n", me->label,
                   code < Q_DIM(errors) && errors[code] != NULL ? errors[code] : "ERROR");
        }
        return prompt(me);
    }
    switch (reply->command) {
    case QP_CMD_STATUS:
        if (me->guard_format) {
            me->guard_format = false;
            const qp_inspection_status_t *s = &reply->data.status;
            if (!s->automatic && !s->motor_running && (s->state == INS_IDLE || s->state == INS_FAULT)) {
                strcpy(me->label, "LittleFS format");
                return send_fs(me, IO_FS_FORMAT, "");
            }
            filesystem_error(me, me->label, STORAGE_BUSY);
            break;
        }
        me->status = reply->data.status;
        return send_fs(me, IO_FS_STATUS, "");
    case QP_CMD_MARKER_SET:
        output(me, "marker:");
        output_markers(me, reply->data.allowed_markers);
        output(me, "\r\n");
        break;
    case QP_CMD_TUNE_GET: print_tune(me, &reply->data.tuning); break;
    case QP_CMD_TUNE_SET: print_tune(me, &reply->data.tuning); break;
    case QP_CMD_TUNE_SAVE: output(me, "tune save: OK\r\n"); break;
    case QP_CMD_SNAP: return start_snapshot(me, reply);
    case QP_CMD_STATS: print_stats(me, &reply->data.metrics); break;
    case QP_CMD_STATS_RESET: platform_uart_reset_stats(); break;
    default: break;
    }
    return prompt(me);
}

static QState filesystem_reply(console_ao_t * const me, const qp_io_fs_reply_t *reply)
{
    if (reply->status == STORAGE_BUSY && (reply->op == IO_FS_READ || reply->op == IO_FS_LIST)) {
        if (!me->retry_stream) { me->stream_wait_ms = platform_perf_ms(); }
        me->retry_stream = true;
        me->retry_due = true;
        return Q_HANDLED();
    }
    me->retry_stream = false;
    if (reply->status != STORAGE_OK) {
        if (reply->op == IO_FS_READ && !me->line_start) { output(me, "\r\n"); }
        filesystem_error(me, me->label, reply->status);
        return prompt(me);
    }
    switch (reply->op) {
    case IO_FS_STATUS:
        if (strcmp(me->label, "qstat") == 0) {
            output(me, "STORAGE step_max_cycles=%" PRIu32 "\r\n", reply->max_storage_cycles);
        } else { print_status(me, reply); }
        break;
    case IO_FS_CD: strcpy(me->cwd, me->path); break;
    case IO_FS_FORMAT: strcpy(me->cwd, "/"); break;
    case IO_FS_READ:
        if (reply->size > 0U) {
            bytes(me, reply->body.data, reply->size);
            me->line_start = reply->body.data[reply->size - 1U] == '\n';
        }
        if (!reply->eof) {
            me->offset = reply->next_offset;
            return transmit(me, NEXT_FILE);
        }
        if (!me->line_start) { output(me, "\r\n"); }
        break;
    case IO_FS_LIST:
        if (!reply->eof) {
            const storage_entry_t *entry = &reply->body.entry;
            if (entry->directory) { output(me, "%s/\r\n", entry->name); }
            else { output(me, "%s (%" PRIu32 " bytes)\r\n", entry->name, entry->size); }
            me->had_entry = true;
            me->offset = reply->next_offset;
            return transmit(me, NEXT_DIRECTORY);
        }
        if (!me->had_entry) { output(me, "(empty)\r\n"); }
        break;
    default: break;
    }
    return prompt(me);
}

static void arm_progress(console_ao_t *me)
{
    const TickType_t ticks = pdMS_TO_TICKS(CONSOLE_POLL_MS);
    (void)QTimeEvt_rearm(&me->progress, ticks == 0U ? 1U : ticks);
}

static QState console_root(console_ao_t * const me, const QEvt * const event)
{
    switch (event->sig) {
    case QP_COMMAND_REPLY_SIG: {
        const qp_command_reply_evt_t *reply = (const qp_command_reply_evt_t *)event;
        if (reply->command == QP_CMD_SNAP && reply->result == QP_RESULT_OK &&
            reply->data.snap.lease_id != 0U && reply->data.snap.lease_id != me->frame.lease_id) {
            consume_frame(me, reply->request_id, reply->data.snap.lease_id, QP_RESULT_CANCELED);
        }
        return Q_HANDLED();
    }
    case QP_IO_TIMER_SIG:
        arm_progress(me);
        if (platform_perf_ms() - me->requested_ms >= REQUEST_TIMEOUT_MS) {
            output(me, "%s: TIMEOUT\r\n", me->label);
            return prompt(me);
        }
        return Q_HANDLED();
    default: return Q_SUPER(&QHsm_top);
    }
}

static bool read_command(console_ao_t *me, char line[PLATFORM_UART_LINE_CAPACITY])
{
    if (!platform_uart_read_line(line, PLATFORM_UART_LINE_CAPACITY, &me->received_cycles)) { return false; }
    me->command_cycles = measurements_mark();
    me->timed = true;
    return true;
}

static QState console_ready(console_ao_t * const me, const QEvt * const event)
{
    if (event->sig == QP_IO_START_SIG) {
        qp_io_uart_start();
        arm_progress(me);
        return prompt(me);
    }
    if (event->sig == QP_IO_UART_SIG || event->sig == QP_IO_TIMER_SIG) {
        if (event->sig == QP_IO_TIMER_SIG) { arm_progress(me); }
        char line[PLATFORM_UART_LINE_CAPACITY];
        return read_command(me, line) ? dispatch(me, line) : Q_HANDLED();
    }
    return Q_SUPER(&console_root);
}

static QState console_controller(console_ao_t * const me, const QEvt * const event)
{
    if (event->sig == QP_COMMAND_REPLY_SIG) {
        const qp_command_reply_evt_t *reply = (const qp_command_reply_evt_t *)event;
        if (reply->request_id == me->pending_id && reply->command == me->command) {
            return command_reply(me, reply);
        }
    }
    return Q_SUPER(&console_root);
}

static QState console_filesystem(console_ao_t * const me, const QEvt * const event)
{
    if (event->sig == QP_IO_FS_REPLY_SIG) {
        const qp_io_fs_reply_t *reply = (const qp_io_fs_reply_t *)event;
        if (reply->id == me->pending_id && reply->op == me->fs_op) {
            return filesystem_reply(me, reply);
        }
    }
    if (event->sig == QP_IO_TIMER_SIG && me->retry_due) {
        arm_progress(me);
        me->retry_due = false;
        if (platform_perf_ms() - me->stream_wait_ms < REQUEST_TIMEOUT_MS) {
            return send_fs(me, me->fs_op, "");
        }
        me->retry_stream = false;
        if (me->fs_op == IO_FS_READ && !me->line_start) { output(me, "\r\n"); }
        output(me, "%s: TIMEOUT\r\n", me->label);
        return prompt(me);
    }
    return Q_SUPER(&console_root);
}

static QState console_transmitting(console_ao_t * const me, const QEvt * const event)
{
    switch (event->sig) {
    case Q_ENTRY_SIG:
        me->tx_ms = platform_perf_ms();
        if (!platform_uart_tx_begin(me->tx, (uint16_t)me->tx_size)) {
            me->tx_ms -= UART_TIMEOUT_MS;
        }
        return Q_HANDLED();
    case QP_IO_TIMER_SIG:
    case QP_IO_UART_SIG:
        if (event->sig == QP_IO_TIMER_SIG) { arm_progress(me); }
        if (!platform_uart_tx_complete()) {
            if (platform_perf_ms() - me->tx_ms < UART_TIMEOUT_MS) { return Q_HANDLED(); }
            platform_uart_tx_abort();
            qp_diag_count_drop(&me->super);
            release_snapshot(me, QP_RESULT_IO);
            me->tx_size = 0U;
            if (me->after != NEXT_READY) { return prompt(me); }
            me->timed = false;
            return Q_TRAN(&console_ready);
        }
        me->tx_size = 0U;
        switch (me->after) {
        case NEXT_FILE: return send_fs(me, IO_FS_READ, "");
        case NEXT_DIRECTORY: return send_fs(me, IO_FS_LIST, "");
        case NEXT_SNAPSHOT: return snapshot_row(me);
        case NEXT_READY: {
            if (me->timed) { measurements_console_done(me->command_cycles, true, me->received_cycles); }
            char line[PLATFORM_UART_LINE_CAPACITY];
            return read_command(me, line) ? dispatch(me, line) : Q_TRAN(&console_ready);
        }
        }
        return Q_HANDLED();
    default: return Q_SUPER(&console_root);
    }
}

static QState console_initial(console_ao_t * const me, const QEvt * const event)
{
    (void)event;
    return Q_TRAN(&console_ready);
}

void qp_io_console_start(QActive *controller)
{
    static const QEvt start = QEVT_INITIALIZER(QP_IO_START_SIG);
    console.controller = controller;
    strcpy(console.cwd, "/");
    QActive_ctor(&console.super, Q_STATE_CAST(&console_initial));
    QTimeEvt_ctorX(&console.progress, &console.super, QP_IO_TIMER_SIG, 0U);
    qp_io_start_ao(&console.super, "UART CLI", CONSOLE_PRIORITY, queue, Q_DIM(queue),
                    stack, sizeof(stack));
    QACTIVE_POST(&console.super, &start, NULL);
}
