#if INFERENCE_LIVE
#include "camera_work.h"
#include "camera_service.h"

#include <stdatomic.h>

typedef enum {
    WORK_IDLE, WORK_CAPTURE, WORK_CAPTURE_WAIT, WORK_CAPTURE_DONE,
    WORK_INFER, WORK_INFER_DONE, WORK_RECOVER, WORK_RECOVER_DONE
} work_phase_t;

/* The App submits one job. A published phase transfers access to its data. */
static _Atomic work_phase_t phase;
static void (*wake_worker)(void);
static ve_result_t status;
static ve_frame_t input_frame;
static inference_result_t prediction;

void camera_work_init(void (*wake)(void))
{
    wake_worker = wake;
    atomic_store(&phase, WORK_IDLE);
}

static void submit(work_phase_t next)
{
    atomic_store(&phase, next);
    wake_worker();
}

bool camera_work_active(void)
{
    const work_phase_t current = atomic_load(&phase);
    return current == WORK_CAPTURE || current == WORK_CAPTURE_WAIT ||
           current == WORK_INFER || current == WORK_RECOVER;
}

bool camera_work_step(void)
{
    const work_phase_t current = atomic_load(&phase);
    switch (current)
    {
    case WORK_CAPTURE:
        status = camera_capture_request();
        if (status == VE_OK)
        {
            atomic_store(&phase, WORK_CAPTURE_WAIT);
            return true;
        }
        if (status == VE_BUSY || status == VE_NOT_READY) { status = VE_IO_ERROR; }
        atomic_store(&phase, WORK_CAPTURE_DONE);
        break;
    case WORK_CAPTURE_WAIT:
        camera_service_process();
        if (g_camera_debug.state == CAMERA_CAPTURING) { return true; }
        atomic_store(&phase, WORK_CAPTURE_DONE);
        break;
    case WORK_INFER:
        status = platform_inference_run(&input_frame, &prediction);
        atomic_store(&phase, WORK_INFER_DONE);
        break;
    case WORK_RECOVER:
        status = camera_service_reinitialize();
        if (status == VE_BUSY) { status = VE_IO_ERROR; }
        atomic_store(&phase, WORK_RECOVER_DONE);
        break;
    default:
        break;
    }
    return false;
}

ve_result_t camera_work_capture(void)
{
    if (atomic_load(&phase) != WORK_IDLE || g_camera_debug.state == CAMERA_CAPTURING ||
        g_camera_debug.state == CAMERA_FRAME_READY) { return VE_BUSY; }
    if (g_camera_debug.color_bars != 0U) { return VE_UNSUPPORTED; }
    submit(WORK_CAPTURE);
    return VE_OK;
}

ve_result_t camera_work_get_frame(ve_frame_t *frame)
{
    const work_phase_t current = atomic_load(&phase);
    if (current == WORK_CAPTURE || current == WORK_CAPTURE_WAIT) { return VE_NOT_READY; }
    if (current != WORK_CAPTURE_DONE) { return VE_INVALID; }
    const ve_result_t ready = status == VE_OK ? camera_frame_get(frame) : status;
    atomic_store(&phase, WORK_IDLE);
    return ready;
}

ve_result_t camera_work_infer(uint32_t sequence, inference_result_t *result)
{
    const work_phase_t current = atomic_load(&phase);
    if (current == WORK_INFER_DONE)
    {
        if (input_frame.sequence != sequence) { return VE_INVALID; }
        if (status == VE_OK) { *result = prediction; }
        const ve_result_t done = status;
        atomic_store(&phase, WORK_IDLE);
        return done;
    }
    if (current != WORK_IDLE) { return VE_BUSY; }
    const ve_result_t ready = camera_frame_get(&input_frame);
    if (ready != VE_OK) { return ready; }
    if (input_frame.sequence != sequence) { return VE_INVALID; }
    submit(WORK_INFER);
    return VE_BUSY;
}

ve_result_t camera_work_release(uint32_t sequence)
{
    const work_phase_t current = atomic_load(&phase);
    if (current != WORK_IDLE && current != WORK_INFER_DONE) { return VE_BUSY; }
    const ve_result_t released = camera_frame_release(sequence);
    if (released == VE_OK && current == WORK_INFER_DONE) { atomic_store(&phase, WORK_IDLE); }
    return released;
}

ve_result_t camera_work_recover(void)
{
    const work_phase_t current = atomic_load(&phase);
    if (current == WORK_RECOVER_DONE)
    {
        const ve_result_t done = status;
        atomic_store(&phase, WORK_IDLE);
        return done;
    }
    if (current == WORK_IDLE) { submit(WORK_RECOVER); }
    return VE_BUSY;
}
#endif
