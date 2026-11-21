#include "camera_platform_fake.h"
#include <string.h>

camera_platform_fake_t camera_platform_fake;

void camera_platform_fake_reset(void)
{
    memset(&camera_platform_fake, 0, sizeof(camera_platform_fake));
    camera_platform_fake.now_ms = 5000U;
    camera_sensor_fake_reset();
}

void platform_camera_power_on(void) { ++camera_platform_fake.powers; }
const ov5640_ops_t *platform_camera_get_ops(void)
{
    return camera_platform_fake.invalid_ops ? NULL : camera_sensor_fake_ops();
}
ve_result_t platform_camera_capture_init(void)
{
    ++camera_platform_fake.inits;
    return camera_platform_fake.init_result;
}
ve_result_t platform_camera_capture_start(uint8_t *data, uint32_t bytes, uint32_t generation)
{
    ++camera_platform_fake.starts;
    camera_platform_fake.payload = data;
    camera_platform_fake.bytes = bytes;
    camera_platform_fake.report = (platform_camera_report_t){
        .generation = generation, .remaining_words = bytes / 4U,
        .capture_active = true, .dma_active = true
    };
    return camera_platform_fake.start_result;
}
void platform_camera_capture_poll(platform_camera_report_t *report)
{
    *report = camera_platform_fake.report;
}
ve_result_t platform_camera_capture_stop(platform_camera_report_t *report)
{
    ++camera_platform_fake.stops;
    if (camera_platform_fake.fail_on_stop) camera_platform_fake.report.dcmi_error |= 1U;
    if (report != NULL) *report = camera_platform_fake.report;
    return camera_platform_fake.stop_result;
}
uint32_t platform_camera_now_ms(void) { return (uint32_t)camera_platform_fake.now_ms; }
uint64_t platform_camera_now_us(void) { return camera_platform_fake.now_ms * 1000U; }
uint32_t platform_camera_cache_enabled(void) { return 0U; }
void platform_camera_buffer_prepare(void *address, uint32_t bytes)
{
    camera_platform_fake.allocation = address;
    camera_platform_fake.allocation_bytes = bytes;
    ++camera_platform_fake.prepared;
}
void platform_camera_buffer_complete(void *address, uint32_t bytes)
{
    (void)address;
    (void)bytes;
    ++camera_platform_fake.completed;
}
