#include "inspection.h"

typedef enum { CAMERA_IDLE, CAMERA_PENDING, CAMERA_HELD } camera_state_t;

static const uint8_t pixels[] = {0x00U, 0xf8U, 0xe0U, 0x07U, 0x1fU, 0x00U, 0xffU, 0xffU};
static camera_state_t camera_state;
static uint32_t sequence, captured_ms;
static bool pass_marker = true;

void inspection_simulate_pass(bool pass)
{
    pass_marker = pass;
}

static void process_camera(void)
{
}

static void state_changed(inspection_state_t state, uint32_t now_ms, bool synthetic)
{
    if (state == INS_CAPTURE_WAIT && synthetic) { captured_ms = now_ms; }
}

static inspection_result_t request_capture(void)
{
    if (camera_state != CAMERA_IDLE) { return INS_BUSY; }
    ++sequence;
    camera_state = CAMERA_PENDING;
    return INS_OK;
}

static inspection_result_t get_frame(inspection_frame_t *frame)
{
    if (camera_state == CAMERA_HELD) { return INS_BUSY; }
    if (camera_state != CAMERA_PENDING) { return INS_NOT_READY; }
    *frame = (inspection_frame_t){
        .pixels = pixels, .bytes = sizeof(pixels), .sequence = sequence,
        .captured_ms = captured_ms, .width = 2U, .height = 2U, .stride = 4U,
        .format = INS_RGB565_LE, .synthetic = true,
    };
    camera_state = CAMERA_HELD;
    return INS_OK;
}

static inspection_result_t release_frame(uint32_t frame_sequence)
{
    if (camera_state != CAMERA_HELD || frame_sequence != sequence) { return INS_IO; }
    camera_state = CAMERA_IDLE;
    return INS_OK;
}

static inspection_result_t infer(const inspection_frame_t *frame, inspection_prediction_t *prediction)
{
    if (camera_state != CAMERA_HELD || !frame->synthetic || frame->sequence != sequence) { return INS_IO; }
    *prediction = (inspection_prediction_t){
        .frame_sequence = sequence, .score_scale = 1000U, .peak_score = 1000,
        .marker_class = pass_marker ? 0U : 1U, .valid = true, .model_used = false,
    };
    return INS_OK;
}

const inspection_services_t inspection_services = {
    .camera_available = true, .inference_available = true, .simulation = true,
    .camera_process = process_camera, .capture_request = request_capture,
    .frame_get = get_frame, .frame_release = release_frame, .infer = infer,
    .state_changed = state_changed,
};
