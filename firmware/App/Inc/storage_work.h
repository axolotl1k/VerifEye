#ifndef APP_STORAGE_WORK_H
#define APP_STORAGE_WORK_H

#include "storage.h"

typedef struct {
    storage_result_t status;
    uint32_t started_ms, started_cycles, elapsed_ms, elapsed_cycles;
} storage_work_result_t;

void storage_work_init(void (*wake)(void), void (*wait)(void));
bool storage_work_process(void);
bool storage_work_busy(void);
bool storage_work_submit_record(const storage_sort_record_t *record, const storage_rgb565_frame_t *defect);
bool storage_work_submit_remount(void);
bool storage_work_take_result(storage_work_result_t *result);
bool storage_work_call(void (*operation)(void *), void *argument);

#endif
