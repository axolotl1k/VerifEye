#ifndef CAMERA_PLATFORM_FAKE_H
#define CAMERA_PLATFORM_FAKE_H
#include "platform_camera.h"
#include "camera_sensor_fake.h"

typedef struct {
    uint64_t now_ms;
    platform_camera_report_t report;
    ve_result_t init_result, start_result, stop_result;
    unsigned starts, stops, inits, powers, prepared, completed;
    uint8_t *payload, *allocation;
    uint32_t bytes, allocation_bytes;
    bool fail_on_stop, invalid_ops;
} camera_platform_fake_t;
extern camera_platform_fake_t camera_platform_fake;
void camera_platform_fake_reset(void);
#endif
