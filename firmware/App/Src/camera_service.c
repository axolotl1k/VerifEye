#include "camera_service.h"
#include "platform_camera.h"
#include "ov5640.h"
#include <stddef.h>

#define GUARD_WORDS 8U
#define GUARD_VALUE 0xC4A53C69UL
#define COMPLETE_EVENTS (PLATFORM_CAMERA_FRAME_END | PLATFORM_CAMERA_DMA_DONE)

typedef struct {
    uint32_t before[GUARD_WORDS];
    uint8_t data[CAMERA_FRAME_BYTES];
    uint32_t after[GUARD_WORDS];
} frame_storage_t;

_Static_assert(CAMERA_FRAME_BYTES == 153600U, "QVGA RGB565 payload");
_Static_assert(CAMERA_FRAME_STRIDE == 640U, "RGB565 stride");
_Static_assert(CAMERA_FRAME_BYTES % sizeof(uint32_t) == 0U, "DMA word units");
_Static_assert(CAMERA_DMA_WORDS == 38400U && CAMERA_DMA_WORDS <= 0xFFFFU,
               "one normal-mode DMA transfer, not HAL multi-buffer mode");
_Static_assert(offsetof(frame_storage_t, data) == 32U, "separate guard cache line");
_Static_assert(sizeof(frame_storage_t) % 32U == 0U, "exclusive cache lines");

_Alignas(32) static frame_storage_t storage;
volatile camera_debug_t g_camera_debug;
static ov5640_t sensor;
static camera_state_t state;
static ve_result_t result = VE_NOT_READY;
static ve_frame_t frame;
static uint32_t generation;
static uint32_t started_ms;
static uint64_t started_us;
static bool initialized;
static bool guards_ok;

static void sensor_diagnostic(void)
{
    g_camera_debug.sensor_error = sensor.diagnostic.error;
    g_camera_debug.failed_register = sensor.diagnostic.reg;
    g_camera_debug.expected_register_value = sensor.diagnostic.expected;
    g_camera_debug.observed_register_value = sensor.diagnostic.observed;
}

static void publish_state(camera_state_t next, ve_result_t next_result)
{
    state = next;
    result = next_result;
    g_camera_debug.result = result;
    g_camera_debug.state = state; /* Publish last; debugger reads after halt. */
}

static void prepare_guards(void)
{
    for (size_t i = 0; i < GUARD_WORDS; ++i)
        storage.before[i] = storage.after[i] = GUARD_VALUE;
    guards_ok = true;
    g_camera_debug.guard_before_ok = 1U;
    g_camera_debug.guard_after_ok = 1U;
}

static void check_guards(void)
{
    bool before = true, after = true;
    for (size_t i = 0; i < GUARD_WORDS; ++i)
    {
        if (storage.before[i] != GUARD_VALUE) before = false;
        if (storage.after[i] != GUARD_VALUE) after = false;
    }
    g_camera_debug.guard_before_ok = before;
    g_camera_debug.guard_after_ok = after;
    guards_ok = before && after;
}

ve_result_t camera_service_config_begin(void)
{
    if (state == CAMERA_CAPTURING || state == CAMERA_FRAME_READY) { return VE_BUSY; }
    initialized = false;
    ve_result_t status = platform_camera_capture_init();
    if (status != VE_OK)
    {
        publish_state(CAMERA_FAILED, status);
        return status;
    }
    platform_camera_power_on();
    sensor = (ov5640_t){0};
    if (!ov5640_init(&sensor, platform_camera_get_ops()))
    {
        sensor.diagnostic.error = OV5640_ERROR_ARGUMENT;
        sensor_diagnostic();
        publish_state(CAMERA_FAILED, VE_IO_ERROR);
        return VE_IO_ERROR;
    }
    return VE_OK;
}

bool camera_service_config_result(const ov5640_config_step_t *step, bool completed, uint8_t observed)
{
    if (ov5640_config_result(&sensor, step, completed, observed)) { return true; }
    sensor_diagnostic();
    publish_state(CAMERA_FAILED, VE_IO_ERROR);
    return false;
}

void camera_service_config_finish(void)
{
    sensor.configured = true;
    g_camera_debug = (camera_debug_t){
        .schema_version = 1U,
        .buffer_address = (uint32_t)(uintptr_t)storage.data,
        .payload_bytes = CAMERA_FRAME_BYTES,
        .width = CAMERA_FRAME_WIDTH, .height = CAMERA_FRAME_HEIGHT,
        .stride_bytes = CAMERA_FRAME_STRIDE, .pixel_format = VE_PIX_RGB565,
        .byte_order = 0U, .dma_words = CAMERA_DMA_WORDS,
        .timestamp_resolution_us = 1000U,
        .dcache_enabled = platform_camera_cache_enabled()
    };
    prepare_guards();
    initialized = true;
    publish_state(CAMERA_IDLE, VE_NOT_READY);
}

ve_result_t camera_service_init(void)
{
    if (initialized && state != CAMERA_FAILED) { return VE_OK; }
    const ve_result_t status = camera_service_config_begin();
    if (status != VE_OK) { return status; }
    if (!ov5640_configure_rgb565_320x240(&sensor, false)) {
        sensor_diagnostic();
        publish_state(CAMERA_FAILED, VE_IO_ERROR);
        return VE_IO_ERROR;
    }
    camera_service_config_finish();
    return VE_OK;
}

ve_result_t camera_service_reinitialize(void)
{
    if (state == CAMERA_CAPTURING || state == CAMERA_FRAME_READY) return VE_BUSY;
    initialized = false;
    return camera_service_init();
}

static bool report_complete(const platform_camera_report_t *report)
{
    return report->generation == generation &&
           (report->events & COMPLETE_EVENTS) == COMPLETE_EVENTS &&
           (report->events & PLATFORM_CAMERA_ERROR) == 0U &&
           report->remaining_words == 0U && !report->capture_active &&
           !report->dma_active && report->dcmi_error == 0U && report->dma_error == 0U;
}

static void finish_capture(ve_result_t status)
{
    platform_camera_report_t report = {0};
    ve_result_t stopped = platform_camera_capture_stop(&report);
    /* Never touch/offer memory while a failed stop could leave DMA writing. */
    if (stopped == VE_OK)
    {
        platform_camera_buffer_complete(&storage, sizeof(storage));
        check_guards();
    }
    else
    {
        guards_ok = false;
        g_camera_debug.guard_before_ok = 0U;
        g_camera_debug.guard_after_ok = 0U;
    }
    if (stopped != VE_OK || !guards_ok || (status == VE_OK && !report_complete(&report)))
        status = VE_IO_ERROR;

    g_camera_debug.events = report.events;
    g_camera_debug.dcmi_error = report.dcmi_error;
    g_camera_debug.dma_error = report.dma_error;
    g_camera_debug.remaining_words = report.remaining_words;
    g_camera_debug.processed_at_us = platform_camera_now_us();
    uint32_t elapsed_ms = platform_camera_now_ms() - started_ms;
    if (status == VE_OK)
    {
        uint32_t frame_ms = report.frame_end_ms - started_ms;
        uint32_t dma_ms = report.dma_end_ms - started_ms;
        elapsed_ms = frame_ms > dma_ms ? frame_ms : dma_ms;
        frame = (ve_frame_t){
            .data = storage.data, .size_bytes = CAMERA_FRAME_BYTES,
            .stride_bytes = CAMERA_FRAME_STRIDE,
            .width = CAMERA_FRAME_WIDTH, .height = CAMERA_FRAME_HEIGHT,
            .format = VE_PIX_RGB565, .sequence = generation,
            .captured_at_us = started_us + (uint64_t)frame_ms * 1000U
        };
        g_camera_debug.captured_at_us = frame.captured_at_us;
    }
    g_camera_debug.capture_elapsed_us = elapsed_ms * 1000U;
    g_camera_debug.timing_valid = status == VE_OK && report.timing_valid;
    g_camera_debug.wait_vsync_us = report.wait_vsync_us;
    g_camera_debug.vsync_dma_us = report.vsync_dma_us;
    publish_state(status == VE_OK ? CAMERA_FRAME_READY : CAMERA_FAILED, status);
}

ve_result_t camera_capture_request(void)
{
    if (state == CAMERA_CAPTURING || state == CAMERA_FRAME_READY) return VE_BUSY;
    if (!initialized) return VE_NOT_READY;
    if (!guards_ok) return VE_IO_ERROR; /* Explicit init required after corruption. */
    prepare_guards();
    platform_camera_buffer_prepare(&storage, sizeof(storage));
    ++generation;
    if (generation == 0U) ++generation;
    started_us = platform_camera_now_us();
    started_ms = (uint32_t)(started_us / 1000U);
    g_camera_debug.sequence = generation;
    g_camera_debug.started_at_us = started_us;
    g_camera_debug.captured_at_us = 0U;
    g_camera_debug.processed_at_us = 0U;
    g_camera_debug.capture_elapsed_us = 0U;
    g_camera_debug.timing_valid = 0U;
    g_camera_debug.wait_vsync_us = 0U;
    g_camera_debug.vsync_dma_us = 0U;
    g_camera_debug.events = 0U;
    g_camera_debug.dcmi_error = 0U;
    g_camera_debug.dma_error = 0U;
    g_camera_debug.remaining_words = CAMERA_DMA_WORDS;
    publish_state(CAMERA_CAPTURING, VE_NOT_READY);
    ve_result_t status = platform_camera_capture_start(storage.data, CAMERA_FRAME_BYTES,
                                                      generation);
    if (status != VE_OK) finish_capture(status);
    return status;
}

void camera_capture_cancel(void)
{
    if (state == CAMERA_CAPTURING) { finish_capture(VE_TIMEOUT); }
}

ve_result_t camera_frame_get(ve_frame_t *out)
{
    if (out == NULL) return VE_INVALID;
    if (state == CAMERA_FAILED) return result;
    if (state != CAMERA_FRAME_READY) return VE_NOT_READY;
    *out = frame;
    return VE_OK;
}

ve_result_t camera_frame_release(uint32_t sequence)
{
    if (state != CAMERA_FRAME_READY) return VE_NOT_READY;
    if (sequence != frame.sequence) return VE_INVALID;
    frame = (ve_frame_t){0};
    publish_state(CAMERA_IDLE, VE_NOT_READY);
    return VE_OK;
}

ve_result_t camera_service_set_color_bars(bool enabled)
{
    if (state == CAMERA_CAPTURING || state == CAMERA_FRAME_READY) return VE_BUSY;
    if (!initialized) return VE_NOT_READY;
    if (!ov5640_set_color_bars(&sensor, enabled))
    {
        initialized = false;
        sensor_diagnostic();
        publish_state(CAMERA_FAILED, VE_IO_ERROR);
        return VE_IO_ERROR;
    }
    g_camera_debug.color_bars = enabled;
    return VE_OK;
}

void camera_service_process(void)
{
    (void)platform_camera_now_us(); /* Service the 32-bit HAL tick extension. */
    if (state == CAMERA_CAPTURING)
    {
        platform_camera_report_t report;
        platform_camera_capture_poll(&report);
        /* Ignore stale generations; their events cannot bypass the timeout. */
        if (report.generation == generation &&
            ((report.events & PLATFORM_CAMERA_ERROR) != 0U ||
             report.dcmi_error != 0U || report.dma_error != 0U))
            finish_capture(VE_IO_ERROR);
        else if (report_complete(&report))
        {
            /* Judge the event time, not a delayed foreground observation. */
            bool late = (uint32_t)(report.frame_end_ms - started_ms) >= CAMERA_CAPTURE_TIMEOUT_MS ||
                        (uint32_t)(report.dma_end_ms - started_ms) >= CAMERA_CAPTURE_TIMEOUT_MS;
            finish_capture(late ? VE_TIMEOUT : VE_OK);
        }
        else if ((uint32_t)(platform_camera_now_ms() - started_ms) >=
                 CAMERA_CAPTURE_TIMEOUT_MS) finish_capture(VE_TIMEOUT);
    }

}

void camera_diagnostic_process(void)
{
    /* Mailbox arguments precede command; writes occur only while halted. */
    uint32_t command = g_camera_debug.command;
    if (command != 0U)
    {
        g_camera_debug.command = 0U;
        ve_result_t command_result = VE_INVALID;
        switch (command)
        {
            case CAMERA_DEBUG_CAPTURE: command_result = camera_capture_request(); break;
            case CAMERA_DEBUG_RELEASE:
                command_result = camera_frame_release(g_camera_debug.release_sequence); break;
            case CAMERA_DEBUG_COLOR_BARS:
                command_result = camera_service_set_color_bars(true); break;
            case CAMERA_DEBUG_SCENE:
                command_result = camera_service_set_color_bars(false); break;
            case CAMERA_DEBUG_REINITIALIZE:
                command_result = camera_service_reinitialize(); break;
            default: break;
        }
        g_camera_debug.command_result = command_result;
    }
}
