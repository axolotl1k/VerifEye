#ifndef TEST_FAKE_FLASH_H
#define TEST_FAKE_FLASH_H
#include "w25q64.h"
typedef struct {
    uint8_t bytes[300];
    size_t length;
} fake_flash_frame_t;
extern fake_flash_frame_t fake_frames[128];
extern unsigned fake_frame_count, fake_transfer_count, fake_fail_on_transfer;
extern unsigned fake_busy_reads;
extern uint32_t fake_time, fake_jedec_id;
extern bool fake_selected, fake_selection_error, fake_force_busy, fake_allow_wren;
extern bool fake_corrupt_reads;
void fake_flash_reset(void);
const w25q64_ops_t *fake_flash_ops(void);
#endif
