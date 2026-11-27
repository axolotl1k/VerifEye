#include "inspection.h"
#include "measurements.h"

#if INFERENCE_LIVE
#include "camera_service.h"
#include "platform_inference.h"

#include <stdio.h>

static inspection_result_t capture_result(ve_result_t result)
{
    switch (result)
    {
    case VE_OK: return INS_OK;
    case VE_BUSY: return INS_BUSY;
    case VE_NOT_READY: return INS_NOT_READY;
    case VE_TIMEOUT: return INS_TIMEOUT;
    case VE_UNSUPPORTED: return INS_UNAVAILABLE;
    default: return INS_IO;
    }
}

static ve_frame_t borrowed;

static inspection_result_t request_capture(void)
{
    if (g_camera_debug.color_bars != 0U) { return INS_UNAVAILABLE; }
    return capture_result(camera_capture_request());
}

static inspection_result_t get_frame(inspection_frame_t *frame)
{
    ve_frame_t ready;
    ve_result_t result = camera_frame_get(&ready);
    if (result != VE_OK) { return capture_result(result); }
    borrowed = ready;
    *frame = (inspection_frame_t){
        .pixels = ready.data, .bytes = ready.size_bytes, .sequence = ready.sequence,
        .captured_ms = (uint32_t)(ready.captured_at_us / 1000U),
        .capture_us = g_camera_debug.capture_elapsed_us,
        .vsync_dma_us = g_camera_debug.vsync_dma_us,
        .camera_timing_valid = g_camera_debug.timing_valid != 0U,
        .width = ready.width, .height = ready.height,
        .stride = ready.stride_bytes <= UINT16_MAX ? (uint16_t)ready.stride_bytes : 0U,
        .format = ready.format == VE_PIX_RGB565 ? INS_RGB565_LE : INS_PIXEL_UNSUPPORTED,
    };
    if (frame->camera_timing_valid) { measurements_record(MEASURE_VSYNC, frame->vsync_dma_us); }
    return INS_OK;
}

static inspection_result_t release_frame(uint32_t sequence)
{
    ve_result_t result = camera_frame_release(sequence);
    if (result == VE_OK) { borrowed = (ve_frame_t){0}; }
    return capture_result(result);
}

static inspection_result_t recover_camera(void)
{
    const ve_result_t result = camera_service_reinitialize();
    printf("[CAMERA] recovery reason=UNIFORM_FRAME result=%u sensor_error=%lu\r\n",
           (unsigned)result, (unsigned long)g_camera_debug.sensor_error);
    fflush(stdout);
    return capture_result(result);
}

static inspection_result_t infer(const inspection_frame_t *frame, inspection_prediction_t *prediction)
{
    if (borrowed.data == NULL || borrowed.data != frame->pixels || borrowed.sequence != frame->sequence)
    {
        printf("[INFERENCE] seq=%lu error=FRAME_MISMATCH\r\n", (unsigned long)frame->sequence);
        fflush(stdout);
        return INS_IO;
    }

    inference_result_t result;
    ve_result_t status = platform_inference_run(&borrowed, &result);
    if (status != VE_OK)
    {
        printf("[INFERENCE] seq=%lu error=RUN_FAILED status=%u\r\n",
               (unsigned long)frame->sequence, (unsigned)status);
        fflush(stdout);
        return status == VE_NOT_READY ? INS_UNAVAILABLE : capture_result(status);
    }

    measurements_record(MEASURE_PREPROCESS, result.preprocess_us);
    measurements_record(MEASURE_INVOKE, result.invoke_us);
    measurements_record(MEASURE_INFERENCE, result.total_us);

    printf("[INFERENCE] seq=%lu result_seq=%lu class=%s score_permille=%u total_us=%lu\r\n",
           (unsigned long)frame->sequence, (unsigned long)result.frame_sequence,
           result.class_name, (unsigned)result.peak_score_permille, (unsigned long)result.total_us);
    fflush(stdout);

    *prediction = (inspection_prediction_t){
        .frame_sequence = result.frame_sequence, .duration_us = result.total_us,
        .preprocess_us = result.preprocess_us, .invoke_us = result.invoke_us,
        .score_scale = 1000U, .peak_score = result.peak_score_permille,
        .marker_class = result.class_id, .valid = result.class_id < INFERENCE_CLASSES,
        .model_used = true,
    };
    return INS_OK;
}

const inspection_services_t *inspection_live_services_init(bool camera_ready, bool inference_ready)
{
    static inspection_services_t live_services;
    live_services = (inspection_services_t){
        .camera_available = camera_ready, .inference_available = inference_ready,
        .camera_process = camera_service_process, .capture_request = request_capture,
        .frame_get = get_frame, .frame_release = release_frame, .recover_camera = recover_camera, .infer = infer,
    };
    borrowed = (ve_frame_t){0};
    return &live_services;
}

#else

static void process_camera(void)
{
}

static inspection_result_t request_capture(void)
{
    return INS_UNAVAILABLE;
}

static inspection_result_t get_frame(inspection_frame_t *frame)
{
    (void)frame;
    return INS_UNAVAILABLE;
}

static inspection_result_t release_frame(uint32_t sequence)
{
    (void)sequence;
    return INS_UNAVAILABLE;
}

const inspection_services_t inspection_services = {
    .camera_available = false,
    .inference_available = false,
    .camera_process = process_camera,
    .capture_request = request_capture,
    .frame_get = get_frame,
    .frame_release = release_frame,
};
#endif
