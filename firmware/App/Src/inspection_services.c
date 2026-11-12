#include "inspection.h"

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
