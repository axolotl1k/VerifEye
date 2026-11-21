#ifndef PLATFORM_CAMERA_H
#define PLATFORM_CAMERA_H

#include "ov5640.h"
#include "verifeye_contract.h"

void platform_camera_power_on(void);
const ov5640_ops_t *platform_camera_get_ops(void);

enum {
    PLATFORM_CAMERA_FRAME_END = 1U,
    PLATFORM_CAMERA_DMA_DONE = 2U,
    PLATFORM_CAMERA_ERROR = 4U
};

typedef struct {
    uint32_t generation;
    uint32_t events;
    uint32_t dcmi_error;
    uint32_t dma_error;
    uint32_t remaining_words;
    uint32_t frame_end_ms;
    uint32_t dma_end_ms;
    bool capture_active;
    bool dma_active;
    bool timing_valid;
    uint32_t wait_vsync_us;
    uint32_t vsync_dma_us;
} platform_camera_report_t;

/* Foreground-only, after GPIO/DMA/DCMI/I2C initialization. */
ve_result_t platform_camera_capture_init(void);
ve_result_t platform_camera_capture_start(uint8_t *data, uint32_t size_bytes,
                                          uint32_t generation);
void platform_camera_capture_poll(platform_camera_report_t *report);
ve_result_t platform_camera_capture_stop(platform_camera_report_t *final_report);
uint32_t platform_camera_now_ms(void);
uint64_t platform_camera_now_us(void); /* HAL tick extended, 1 ms resolution. */
uint32_t platform_camera_cache_enabled(void);
/* Ranges must own whole 32-byte lines, including buffer guards. */
void platform_camera_buffer_prepare(void *address, uint32_t bytes);
void platform_camera_buffer_complete(void *address, uint32_t bytes);

/* Called only from the corresponding Core IRQ routes. */
void platform_camera_dcmi_irq(void);
void platform_camera_dma_irq(void);

#endif
