#ifndef CAMERA_SERVICE_H
#define CAMERA_SERVICE_H

#include <stdbool.h>
#include "verifeye_contract.h"
#include "ov5640.h"

#define CAMERA_FRAME_WIDTH 320U
#define CAMERA_FRAME_HEIGHT 240U
#define CAMERA_BYTES_PER_PIXEL 2U
#define CAMERA_FRAME_STRIDE (CAMERA_FRAME_WIDTH * CAMERA_BYTES_PER_PIXEL)
#define CAMERA_FRAME_BYTES (CAMERA_FRAME_STRIDE * CAMERA_FRAME_HEIGHT)
#define CAMERA_DMA_WORDS (CAMERA_FRAME_BYTES / sizeof(uint32_t))
#define CAMERA_CAPTURE_TIMEOUT_MS 1000U /* Diagnostic bound, not the 100 ms PRD. */

typedef enum {
    CAMERA_UNINITIALIZED = 0, CAMERA_IDLE, CAMERA_CAPTURING,
    CAMERA_FRAME_READY, CAMERA_FAILED
} camera_state_t;

enum {
    CAMERA_DEBUG_CAPTURE = 1U, CAMERA_DEBUG_RELEASE = 2U,
    CAMERA_DEBUG_COLOR_BARS = 3U, CAMERA_DEBUG_SCENE = 4U,
    CAMERA_DEBUG_REINITIALIZE = 5U
};

/* Debug schema v1: byte_order=0 is RGB565 LE, R[15:11],G[10:5],B[4:0].
 * Timestamps have 1 ms resolution; elapsed excludes debugger extraction. */
typedef struct {
    uint32_t schema_version;
    uint32_t state;
    uint32_t result;
    uint32_t sequence;
    uint32_t buffer_address;
    uint32_t payload_bytes;
    uint32_t width;
    uint32_t height;
    uint32_t stride_bytes;
    uint32_t pixel_format;
    uint32_t byte_order;
    uint32_t color_bars;
    uint32_t dma_words;
    uint32_t remaining_words;
    uint32_t events;
    uint32_t dcmi_error;
    uint32_t dma_error;
    uint32_t guard_before_ok;
    uint32_t guard_after_ok;
    uint32_t dcache_enabled;
    uint32_t sensor_error;
    uint32_t failed_register;
    uint32_t expected_register_value;
    uint32_t observed_register_value;
    uint32_t timestamp_resolution_us;
    uint32_t capture_elapsed_us;
    uint64_t started_at_us;
    uint64_t captured_at_us;
    uint64_t processed_at_us;
    uint32_t command;
    uint32_t release_sequence;
    uint32_t command_result;
    uint32_t timing_valid;
    uint32_t wait_vsync_us;
    uint32_t vsync_dma_us;
} camera_debug_t;

extern volatile camera_debug_t g_camera_debug;

/* Foreground only. Init after camera power-on/self-test; idempotent unless FAILED.
 * Init/mode changes block; capture/process do not wait for a frame. */
ve_result_t camera_service_init(void);
ve_result_t camera_service_reinitialize(void);
ve_result_t camera_service_config_begin(void);
bool camera_service_config_result(const ov5640_config_step_t *step, bool completed, uint8_t observed);
void camera_service_config_finish(void);
void camera_capture_cancel(void);
void camera_service_process(void);
/* Mode/reinit commands block while idle/failed, outside the capture poll. */
void camera_diagnostic_process(void);
ve_result_t camera_capture_request(void);
/* The returned view remains owned until release of its matching sequence. */
ve_result_t camera_frame_get(ve_frame_t *out);
ve_result_t camera_frame_release(uint32_t sequence);
ve_result_t camera_service_set_color_bars(bool enabled);

#endif
