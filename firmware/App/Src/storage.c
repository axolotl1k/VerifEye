#include "storage.h"
#include "flash_block.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#ifdef INSPECTION_SIMULATION
#define SORT_LOG_PATH "/logs/sim-sort.csv"
#define DEFECT_FILE_PREFIX "/defects/sim-"
#else
#define SORT_LOG_PATH "/logs/sort.csv"
#define DEFECT_FILE_PREFIX "/defects/"
#endif
#define DEFECT_MAX_BYTES (320U * 240U * 2U)

static storage_result_t finish_write(storage_result_t status)
{
    if (status == STORAGE_OK) {
        status = platform_storage_sync();
    }
    storage_result_t closed = platform_storage_close();
    return status == STORAGE_OK ? closed : status;
}

#define SETTINGS_MAGIC 0x5645U
#define SETTINGS_LEGACY_VERSION 1U
#define SETTINGS_VERSION 2U

typedef struct {
    uint16_t magic, version;
    uint16_t block_threshold, clear_threshold, blocked_when_low, allowed_markers;
    uint16_t pass_angle, reject_angle, neutral_angle;
    uint16_t gate_hold_ms, motor_settle_ms, motor_release_ms, light_settle_ms;
    uint16_t jam_timeout_ms, beam_confirm_ms, jam_retry;
} saved_settings_t;

storage_result_t storage_load_settings(inspection_config_t *config)
{
    storage_result_t status = platform_storage_open(STORAGE_SETTINGS_PATH, STORAGE_READ);
    if (status != STORAGE_OK) { return status; }
    uint8_t bytes[sizeof(saved_settings_t) + 1U];
    size_t count;
    status = platform_storage_read(bytes, sizeof(bytes), &count);
    const storage_result_t closed = platform_storage_close();
    if (status != STORAGE_OK) { return status; }
    if (closed != STORAGE_OK) { return closed; }
    if (count != sizeof(saved_settings_t)) { return STORAGE_INVALID; }

    saved_settings_t saved;
    memcpy(&saved, bytes, sizeof(saved));
    const bool legacy = saved.version == SETTINGS_LEGACY_VERSION;
    if (saved.magic != SETTINGS_MAGIC || (!legacy && saved.version != SETTINGS_VERSION) ||
        saved.blocked_when_low > 1U || saved.jam_retry > 1U)
    {
        return STORAGE_INVALID;
    }

    config->block_threshold = saved.block_threshold;
    config->clear_threshold = saved.clear_threshold;
    config->blocked_when_low = saved.blocked_when_low != 0U;
    config->allowed_markers = saved.allowed_markers;
    config->pass_angle = legacy ? INS_GATE_OFF_DEG : saved.pass_angle;
    config->reject_angle = legacy ? INS_GATE_ON_DEG : saved.reject_angle;
    config->neutral_angle = legacy ? INS_GATE_OFF_DEG : saved.neutral_angle;
    config->gate_hold_ms = saved.gate_hold_ms;
    config->motor_settle_ms = saved.motor_settle_ms;
    config->motor_release_ms = saved.motor_release_ms;
    config->settle_ms = saved.light_settle_ms;
    config->jam_timeout_ms = saved.jam_timeout_ms;
    config->beam_confirm_ms = saved.beam_confirm_ms;
    config->jam_retry_enabled = saved.jam_retry != 0U;
    return STORAGE_OK;
}

storage_result_t storage_save_settings(const inspection_config_t *config)
{
    const saved_settings_t saved = {
        .magic = SETTINGS_MAGIC, .version = SETTINGS_VERSION,
        .block_threshold = config->block_threshold, .clear_threshold = config->clear_threshold,
        .blocked_when_low = config->blocked_when_low, .allowed_markers = config->allowed_markers,
        .pass_angle = config->pass_angle, .reject_angle = config->reject_angle,
        .neutral_angle = config->neutral_angle, .gate_hold_ms = (uint16_t)config->gate_hold_ms,
        .motor_settle_ms = (uint16_t)config->motor_settle_ms,
        .motor_release_ms = (uint16_t)config->motor_release_ms, .light_settle_ms = (uint16_t)config->settle_ms,
        .jam_timeout_ms = (uint16_t)config->jam_timeout_ms, .beam_confirm_ms = (uint16_t)config->beam_confirm_ms,
        .jam_retry = config->jam_retry_enabled,
    };
    storage_result_t status = platform_storage_remove_file(STORAGE_PENDING_SETTINGS_PATH);
    if (status != STORAGE_OK && status != STORAGE_NOT_FOUND) { return status; }
    status = platform_storage_open(STORAGE_PENDING_SETTINGS_PATH, STORAGE_CREATE_NEW);
    if (status != STORAGE_OK) { return status; }
    status = finish_write(platform_storage_write(&saved, sizeof(saved)));
    if (status == STORAGE_OK)
    {
        status = platform_storage_replace_file(STORAGE_PENDING_SETTINGS_PATH, STORAGE_SETTINGS_PATH);
    }
    return status;
}

static storage_result_t check_directory(const char *path)
{
    storage_result_t r = platform_storage_dir_open(path);
    if (r != STORAGE_OK) { return r; }
    return platform_storage_dir_close();
}

static storage_result_t ensure_directory(const char *path)
{
    storage_result_t r = platform_storage_mkdir(path);
    return r == STORAGE_EXISTS ? check_directory(path) : r;
}

static storage_result_t mount_and_prepare(void)
{
    storage_result_t r = platform_storage_mount();
    if (r != STORAGE_OK) { return r; }
    r = ensure_directory("/logs");
    if (r != STORAGE_OK) { return r; }
    return ensure_directory("/defects");
}

storage_result_t storage_init(w25q64_t *flash)
{
    storage_result_t r = platform_storage_init(flash, 0U,
                            FLASH_CAPACITY_BYTES / FLASH_BLOCK_BYTES);
    return r == STORAGE_OK ? mount_and_prepare() : r;
}

storage_result_t storage_remount(void)
{
    storage_result_t r = platform_storage_unmount();
    if (r != STORAGE_OK) { return r; }
    r = platform_storage_mount();
    if (r != STORAGE_OK) { return r; }
    r = check_directory("/logs");
    return r == STORAGE_OK ? check_directory("/defects") : r;
}

storage_result_t storage_provision(void)
{
    storage_result_t r = platform_storage_format_unmounted();
    return r == STORAGE_OK ? mount_and_prepare() : r;
}

storage_result_t storage_reformat(void)
{
    if (platform_storage_mounted())
    {
        storage_result_t status = platform_storage_unmount();
        if (status != STORAGE_OK) { return status; }
    }
    return storage_provision();
}

storage_result_t storage_write_check(void)
{
    return storage_write_text("/logs/check.txt", "VerifEye LittleFS persistence check");
}

storage_result_t storage_inspection_space(void)
{
    /* Allow for LittleFS CTZ links and a metadata update in addition to the frame. */
    const uint32_t data_per_block = FLASH_BLOCK_BYTES - 64U;
    const uint32_t required = (DEFECT_MAX_BYTES + data_per_block - 1U) / data_per_block + 2U;
    uint32_t free = 0U;
    const storage_result_t status = platform_storage_free_blocks(&free);
    if (status != STORAGE_OK) { return status; }
    return free >= required ? STORAGE_OK : STORAGE_NO_SPACE;
}

static storage_result_t store_text(const char *path, const char *text, storage_open_mode_t mode)
{
    if (text == NULL || text[0] == '\0') { return STORAGE_INVALID; }

    char line[STORAGE_CHUNK_BYTES];
    int length = snprintf(line, sizeof(line), "%s\r\n", text);
    if (length <= 0 || (size_t)length >= sizeof(line)) { return STORAGE_INVALID; }

    storage_result_t status = platform_storage_open(path, mode);
    if (status != STORAGE_OK) { return status; }
    return finish_write(platform_storage_write(line, (size_t)length));
}

storage_result_t storage_write_text(const char *path, const char *text)
{
    return store_text(path, text, STORAGE_CREATE_NEW);
}

storage_result_t storage_append_text(const char *path, const char *text)
{
    return store_text(path, text, STORAGE_APPEND);
}

storage_result_t storage_append_sort(const storage_sort_record_t *record)
{
    if (record == NULL ||
        (record->marker_class_id >= 16U && record->marker_class_id != STORAGE_MARKER_UNKNOWN)) {
        return STORAGE_INVALID;
    }

    const char *outcome;
    switch (record->outcome) {
    case STORAGE_SORT_PASS: outcome = "PASS"; break;
    case STORAGE_SORT_REJECT: outcome = "REJECT"; break;
    case STORAGE_SORT_ERROR: outcome = "ERROR"; break;
    default: return STORAGE_INVALID;
    }

    char numeric_error[11];
    const char *error = record->error_name;
    if (error == NULL)
    {
        (void)snprintf(numeric_error, sizeof(numeric_error), "%" PRIu32, record->error_code);
        error = numeric_error;
    }
    else
    {
        const size_t valid = strspn(error, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_");
        if (valid == 0U || valid > 31U || error[valid] != '\0') { return STORAGE_INVALID; }
    }

    char line[128];
    int length = snprintf(line, sizeof(line),
                          "%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%u,%s,%" PRId32
                          ",%" PRIu32 ",%s\n",
                          record->sequence, record->trigger_ms, record->completed_ms,
                          (unsigned)record->marker_class_id, outcome, record->peak_score,
                          record->score_scale, error);
    if (length <= 0 || (size_t)length >= sizeof(line)) { return STORAGE_INVALID; }
    storage_result_t status = platform_storage_open(SORT_LOG_PATH, STORAGE_APPEND);
    if (status != STORAGE_OK) { return status; }
    return finish_write(platform_storage_write(line, (size_t)length));
}

storage_result_t storage_defect_begin(storage_defect_write_t *job, const storage_rgb565_frame_t *frame)
{
    if (job == NULL || job->open || frame == NULL || frame->pixels == NULL || frame->width == 0U ||
        frame->height == 0U || frame->stride < 2U * frame->width ||
        frame->bytes != (size_t)frame->stride * frame->height ||
        frame->bytes > DEFECT_MAX_BYTES) {
        return STORAGE_INVALID;
    }

    int length = snprintf(job->path, sizeof(job->path),
                          DEFECT_FILE_PREFIX "%08" PRIx32 "-%08" PRIx32 ".rgb565",
                          frame->sequence, frame->captured_ms);
    if (length <= 0 || (size_t)length >= sizeof(job->path)) { return STORAGE_INVALID; }

    char header[96];
    length = snprintf(header, sizeof(header),
                      "VERIFEYE_RGB565_LE,1,%" PRIu32 ",%" PRIu32 ",%u,%u,%u,%" PRIu32 "\n",
                      frame->sequence, frame->captured_ms, (unsigned)frame->width,
                      (unsigned)frame->height, (unsigned)frame->stride, (uint32_t)frame->bytes);
    if (length <= 0 || (size_t)length >= sizeof(header)) { return STORAGE_INVALID; }

    storage_result_t status = platform_storage_remove_file(STORAGE_PENDING_DEFECT_PATH);
    if (status != STORAGE_OK && status != STORAGE_NOT_FOUND) { return status; }
    status = platform_storage_open(STORAGE_PENDING_DEFECT_PATH, STORAGE_CREATE_NEW);
    if (status != STORAGE_OK) { return status; }

    job->frame = *frame;
    job->offset = 0U;
    job->open = true;
    status = platform_storage_write(header, (size_t)length);
    if (status != STORAGE_OK) { storage_defect_cancel(job); }
    return status;
}

storage_result_t storage_defect_step(storage_defect_write_t *job)
{
    if (job == NULL || !job->open) { return STORAGE_INVALID; }
    if (job->offset < job->frame.bytes) {
        size_t count = job->frame.bytes - job->offset;
        if (count > STORAGE_CHUNK_BYTES) { count = STORAGE_CHUNK_BYTES; }
        const storage_result_t status = platform_storage_write(job->frame.pixels + job->offset, count);
        if (status != STORAGE_OK) { storage_defect_cancel(job); return status; }
        job->offset += count;
        return STORAGE_BUSY;
    }

    storage_result_t status = finish_write(STORAGE_OK);
    job->open = false;
    if (status == STORAGE_OK) {
        status = platform_storage_publish_file(STORAGE_PENDING_DEFECT_PATH, job->path);
    }
    if (status != STORAGE_OK) {
        (void)platform_storage_remove_file(STORAGE_PENDING_DEFECT_PATH);
    }
    return status;
}

void storage_defect_cancel(storage_defect_write_t *job)
{
    if (job == NULL || !job->open) { return; }
    (void)platform_storage_close();
    job->open = false;
    (void)platform_storage_remove_file(STORAGE_PENDING_DEFECT_PATH);
}

storage_result_t storage_save_defect(const storage_rgb565_frame_t *frame)
{
    storage_defect_write_t job = {0};
    storage_result_t status = storage_defect_begin(&job, frame);
    if (status != STORAGE_OK) { return status; }
    do { status = storage_defect_step(&job); } while (status == STORAGE_BUSY);
    return status;
}
const char *storage_result_text(storage_result_t r)
{
    switch (r) {
    case STORAGE_OK: return "OK";
    case STORAGE_BUSY: return "BUSY";
    case STORAGE_NOT_MOUNTED: return "NOT_MOUNTED";
    case STORAGE_INVALID: return "INVALID";
    case STORAGE_IO: return "IO_ERROR";
    case STORAGE_CORRUPT: return "UNFORMATTED_OR_CORRUPT";
    case STORAGE_NO_SPACE: return "NO_SPACE";
    case STORAGE_NOT_FOUND: return "NOT_FOUND";
    case STORAGE_EXISTS: return "EXISTS";
    case STORAGE_READ_ONLY: return "READ_ONLY";
    default: return "UNKNOWN_ERROR";
    }
}
