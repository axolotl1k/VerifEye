#ifndef APP_STORAGE_H
#define APP_STORAGE_H

#include "platform_storage.h"
#include "inspection.h"

storage_result_t storage_init(w25q64_t *flash);
storage_result_t storage_remount(void);
storage_result_t storage_provision(void);
storage_result_t storage_reformat(void);
storage_result_t storage_write_check(void);
storage_result_t storage_inspection_space(void);
storage_result_t storage_write_text(const char *path, const char *text);
storage_result_t storage_append_text(const char *path, const char *text);
const char *storage_result_text(storage_result_t result);
storage_result_t storage_load_settings(inspection_config_t *config);
storage_result_t storage_save_settings(const inspection_config_t *config);

typedef enum {
    STORAGE_SORT_PASS,
    STORAGE_SORT_REJECT,
    STORAGE_SORT_ERROR
} storage_sort_outcome_t;

#define STORAGE_MARKER_UNKNOWN UINT8_MAX

#ifdef INSPECTION_SIMULATION
#define STORAGE_PENDING_DEFECT_PATH "/defects/.sim-pending"
#define STORAGE_SETTINGS_PATH "/.sim-settings"
#define STORAGE_PENDING_SETTINGS_PATH "/.sim-settings-pending"
#else
#define STORAGE_PENDING_DEFECT_PATH "/defects/.pending"
#define STORAGE_SETTINGS_PATH "/.settings"
#define STORAGE_PENDING_SETTINGS_PATH "/.settings-pending"
#endif

typedef struct {
    uint32_t sequence;
    uint32_t trigger_ms;
    uint32_t completed_ms;
    uint8_t marker_class_id;
    storage_sort_outcome_t outcome;
    int32_t peak_score;
    uint32_t score_scale;
    uint32_t error_code;
    const char *error_name;
} storage_sort_record_t;

storage_result_t storage_append_sort(const storage_sort_record_t *record);

typedef struct {
    const uint8_t *pixels;
    size_t bytes;
    uint32_t sequence;
    uint32_t captured_ms;
    uint16_t width;
    uint16_t height;
    uint16_t stride;
} storage_rgb565_frame_t;

typedef struct {
    storage_rgb565_frame_t frame;
    size_t offset;
    char path[STORAGE_PATH_CAPACITY];
    bool open;
} storage_defect_write_t;

storage_result_t storage_defect_begin(storage_defect_write_t *job, const storage_rgb565_frame_t *frame);
storage_result_t storage_defect_step(storage_defect_write_t *job);
void storage_defect_cancel(storage_defect_write_t *job);
storage_result_t storage_save_defect(const storage_rgb565_frame_t *frame);

#endif
