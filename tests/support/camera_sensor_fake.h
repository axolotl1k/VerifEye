#ifndef CAMERA_SENSOR_FAKE_H
#define CAMERA_SENSOR_FAKE_H
#include "ov5640.h"

typedef struct {
    uint8_t registers[65536];
    uint16_t write_regs[512], read_regs[512];
    uint8_t write_values[512];
    unsigned writes, reads, fail_write, fail_read;
    uint16_t mismatch_reg;
    bool mismatch;
    uint32_t delay_ms;
} camera_sensor_fake_t;

extern camera_sensor_fake_t camera_sensor_fake;
void camera_sensor_fake_reset(void);
const ov5640_ops_t *camera_sensor_fake_ops(void);
#endif
