#ifndef APP_CONSOLE_H
#define APP_CONSOLE_H

#include "storage.h"
#include "inspection.h"

void console_init(storage_result_t *storage_status, inspection_t *inspection,
                  bool (*flash_ready)(void),
                  bool (*set_gate)(uint16_t angle), bool (*set_calibration_light)(uint8_t percent));
void console_attach_task(void (*wait_for_app)(void), void (*wake_console)(void));
void console_process_app(void);
bool console_process(void);
bool console_busy(void);
bool console_snapshot_active(void);

#endif
