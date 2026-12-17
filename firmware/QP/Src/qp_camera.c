#include "qp_board.h"
#include "qp_control_signals.h"
#include "camera_service.h"
#include "measurements.h"
#include "platform_camera.h"
#include "platform_inference.h"
#include "platform_perf.h"

enum {
    CAMERA_PRIORITY = 1U, CAMERA_QUEUE_LENGTH = 12U, CAMERA_STACK_WORDS = 1280U,
    CAMERA_CONFIG_IO_MS = 10U, CAMERA_CHECK_ROWS = 8U, CAMERA_SETTLE_CHECKS = 4U
};

typedef struct {
    QActive super;
    QTimeEvt timeout, stabilize;
    QActive *controller;
    qp_request_id_t request;
    qp_camera_op_t operation;
    ve_frame_t buffer;
    inspection_frame_t view;
    ov5640_config_step_t setting;
    size_t config_index;
    uint16_t check_row;
    uint8_t settle_checks;
    uint32_t started_ms, wait_ms, bus_generation;
    bool camera_ready, inference_ready, bus_pending;
} qp_camera_t;

static qp_camera_t camera;
static QEvtPtr queue[CAMERA_QUEUE_LENGTH];
static StackType_t stack[CAMERA_STACK_WORDS];
static const QEvt start = QEVT_INITIALIZER(QP_CAM_START_SIG);
static const QEvt check = QEVT_INITIALIZER(QP_CAM_CHECK_SIG);

QActive * const qp_camera_ao = &camera.super;

static QState camera_live(qp_camera_t * const me, const QEvt * const event);
static QState camera_available(qp_camera_t * const me, const QEvt * const event);
static QState camera_capturing(qp_camera_t * const me, const QEvt * const event);
static QState camera_checking(qp_camera_t * const me, const QEvt * const event);
static QState camera_configuring(qp_camera_t * const me, const QEvt * const event);
static QState camera_leased(qp_camera_t * const me, const QEvt * const event);

static qp_result_t result_from_driver(ve_result_t result)
{
    switch (result) {
    case VE_OK: return QP_RESULT_OK;
    case VE_BUSY: return QP_RESULT_BUSY;
    case VE_INVALID: return QP_RESULT_INVALID;
    case VE_NOT_READY:
    case VE_UNSUPPORTED: return QP_RESULT_UNAVAILABLE;
    case VE_TIMEOUT: return QP_RESULT_TIMEOUT;
    default: return QP_RESULT_IO;
    }
}

static void report_ready(qp_camera_t *me)
{
    if (me->controller == NULL) { return; }
    qp_camera_ready_evt_t *reply = Q_NEW(qp_camera_ready_evt_t, QP_CAM_READY_SIG);
    reply->camera_ready = me->camera_ready;
    reply->inference_ready = me->inference_ready;
    QACTIVE_POST(me->controller, &reply->super, me);
}

static qp_camera_reply_evt_t *reply_to(qp_request_id_t request, qp_camera_op_t operation,
                                       qp_result_t status, qp_lease_id_t lease)
{
    qp_camera_reply_evt_t *reply = Q_NEW(qp_camera_reply_evt_t, QP_CAMERA_REPLY_SIG);
    reply->request_id = request;
    reply->operation = operation;
    reply->result = status;
    reply->lease_id = lease;
    reply->uniform = false;
    return reply;
}

static void reply_status(qp_camera_t *me, qp_request_id_t request, qp_camera_op_t operation,
                         qp_result_t status, qp_lease_id_t lease)
{
    QACTIVE_POST(me->controller, &reply_to(request, operation, status, lease)->super, me);
}

static void reply_current(qp_camera_t *me, qp_result_t status)
{
    reply_status(me, me->request, me->operation, status, 0U);
}

static void wait_for(qp_camera_t *me, uint32_t milliseconds)
{
    me->started_ms = platform_perf_ms();
    me->wait_ms = milliseconds;
    (void)QTimeEvt_rearm(&me->timeout, qp_board_ticks(milliseconds));
}

static bool deadline_reached(qp_camera_t *me)
{
    const uint32_t elapsed = platform_perf_ms() - me->started_ms;
    if (elapsed >= me->wait_ms) { return true; }
    (void)QTimeEvt_rearm(&me->timeout, qp_board_ticks(me->wait_ms - elapsed));
    return false;
}

static bool cancel_current(const qp_camera_t *me, const QEvt *event)
{
    return ((const qp_cancel_evt_t *)event)->request_id == me->request;
}

static bool schedule_setting(qp_camera_t *me)
{
    if (!ov5640_config_step(me->config_index, false, &me->setting)) {
        camera_service_config_finish();
        me->camera_ready = true;
        report_ready(me);
        reply_current(me, QP_RESULT_OK);
        return false;
    }
    if (me->setting.kind == OV5640_CONFIG_DELAY) {
        wait_for(me, me->setting.reg);
        return true;
    }
    if (++me->bus_generation == 0U) { ++me->bus_generation; }
    me->bus_pending = qp_board_sccb_start(&me->setting, me->bus_generation);
    if (me->bus_pending) {
        wait_for(me, CAMERA_CONFIG_IO_MS);
        return true;
    }
    (void)camera_service_config_result(&me->setting, false, 0U);
    reply_current(me, QP_RESULT_IO);
    return false;
}

static QState camera_configuring(qp_camera_t * const me, const QEvt * const event)
{
    switch (event->sig) {
    case QP_CAM_SCCB_DONE_SIG: {
        const qp_sccb_done_evt_t *done = (const qp_sccb_done_evt_t *)event;
        if (!me->bus_pending || done->generation != me->bus_generation) { return Q_HANDLED(); }
        me->bus_pending = false;
        (void)QTimeEvt_disarm(&me->timeout);
        if (!camera_service_config_result(&me->setting, done->ok, done->value)) {
            qp_board_sccb_abort();
            reply_current(me, QP_RESULT_IO);
            return Q_TRAN(&camera_available);
        }
        ++me->config_index;
        return schedule_setting(me) ? Q_HANDLED() : Q_TRAN(&camera_available);
    }
    case QP_CAM_TIMEOUT_SIG:
        if (!deadline_reached(me)) { return Q_HANDLED(); }
        if (me->bus_pending) {
            qp_board_sccb_abort();
            me->bus_pending = false;
            (void)camera_service_config_result(&me->setting, false, 0U);
            reply_current(me, QP_RESULT_TIMEOUT);
            return Q_TRAN(&camera_available);
        }
        ++me->config_index;
        return schedule_setting(me) ? Q_HANDLED() : Q_TRAN(&camera_available);
    case QP_CANCEL_SIG:
        if (!cancel_current(me, event)) { return Q_HANDLED(); }
        (void)QTimeEvt_disarm(&me->timeout);
        if (me->bus_pending) {
            qp_board_sccb_abort();
            me->bus_pending = false;
        }
        reply_current(me, QP_RESULT_CANCELED);
        return Q_TRAN(&camera_available);
    default:
        return Q_SUPER(&camera_live);
    }
}

static void frame_reply(qp_camera_t *me, bool uniform)
{
    qp_camera_reply_evt_t *reply = reply_to(me->request, QP_CAMERA_CAPTURE, QP_RESULT_OK, me->view.sequence);
    reply->data.capture = (qp_frame_view_t){ .frame = me->view, .lease_id = me->view.sequence };
    reply->uniform = uniform;
    QACTIVE_POST(me->controller, &reply->super, me);
}

static QState camera_checking(qp_camera_t * const me, const QEvt * const event)
{
    switch (event->sig) {
    case QP_CAM_CHECK_SIG: {
        const uint8_t *pixels = me->view.pixels;
        const uint8_t low = pixels[0];
        const uint8_t high = pixels[1];
        const size_t row_bytes = 2U * me->view.width;
        for (unsigned i = 0U; i < CAMERA_CHECK_ROWS && me->check_row < me->view.height; ++i, ++me->check_row) {
            const uint8_t *row = pixels + (size_t)me->check_row * me->view.stride;
            for (size_t x = 0U; x < row_bytes; x += 2U) {
                if (row[x] != low || row[x + 1U] != high) {
                    frame_reply(me, false);
                    return Q_TRAN(&camera_leased);
                }
            }
        }
        if (me->check_row == me->view.height) {
            frame_reply(me, true);
            return Q_TRAN(&camera_leased);
        }
        QACTIVE_POST(&me->super, &check, me);
        return Q_HANDLED();
    }
    case QP_CANCEL_SIG:
        if (!cancel_current(me, event)) { return Q_HANDLED(); }
        (void)camera_frame_release(me->view.sequence);
        me->view = (inspection_frame_t){0};
        reply_current(me, QP_RESULT_CANCELED);
        return Q_TRAN(&camera_available);
    default:
        return Q_SUPER(&camera_live);
    }
}

static QState camera_capturing(qp_camera_t * const me, const QEvt * const event)
{
    switch (event->sig) {
    case Q_EXIT_SIG:
        (void)QTimeEvt_disarm(&me->stabilize);
        return Q_HANDLED();
    case QP_CAM_IRQ_SIG:
    case QP_CAM_STABILIZE_SIG:
    case QP_CAM_TIMEOUT_SIG: {
        if (event->sig == QP_CAM_TIMEOUT_SIG && !deadline_reached(me)) { return Q_HANDLED(); }
        camera_service_process();
        const ve_result_t result = camera_frame_get(&me->buffer);
        if (result == VE_NOT_READY) {
            if (event->sig != QP_CAM_TIMEOUT_SIG) {
                platform_camera_report_t report;
                platform_camera_capture_poll(&report);
                const uint32_t complete = PLATFORM_CAMERA_FRAME_END | PLATFORM_CAMERA_DMA_DONE;
                if ((report.events & complete) == complete && me->settle_checks < CAMERA_SETTLE_CHECKS) {
                    ++me->settle_checks;
                    (void)QTimeEvt_rearm(&me->stabilize, qp_board_ticks(1U));
                }
                return Q_HANDLED();
            }
            camera_capture_cancel();
            reply_current(me, QP_RESULT_TIMEOUT);
            return Q_TRAN(&camera_available);
        }
        (void)QTimeEvt_disarm(&me->timeout);
        if (result != VE_OK) {
            reply_current(me, result_from_driver(result));
            return Q_TRAN(&camera_available);
        }
        me->view = (inspection_frame_t){
            .pixels = me->buffer.data, .bytes = me->buffer.size_bytes, .sequence = me->buffer.sequence,
            .captured_ms = (uint32_t)(me->buffer.captured_at_us / 1000U),
            .capture_us = g_camera_debug.capture_elapsed_us,
            .vsync_dma_us = g_camera_debug.vsync_dma_us,
            .camera_timing_valid = g_camera_debug.timing_valid != 0U,
            .width = me->buffer.width, .height = me->buffer.height,
            .stride = (uint16_t)me->buffer.stride_bytes,
            .format = INS_RGB565_LE,
        };
        if (!inspection_frame_valid(&me->view, false)) {
            (void)camera_frame_release(me->buffer.sequence);
            reply_current(me, QP_RESULT_IO);
            return Q_TRAN(&camera_available);
        }
        if (me->view.camera_timing_valid) {
            measurements_record(MEASURE_VSYNC, me->view.vsync_dma_us);
        }
        me->check_row = 0U;
        QACTIVE_POST(&me->super, &check, me);
        return Q_TRAN(&camera_checking);
    }
    case QP_CANCEL_SIG:
        if (!cancel_current(me, event)) { return Q_HANDLED(); }
        (void)QTimeEvt_disarm(&me->timeout);
        camera_capture_cancel();
        reply_current(me, QP_RESULT_CANCELED);
        return Q_TRAN(&camera_available);
    default:
        return Q_SUPER(&camera_live);
    }
}

static void infer(qp_camera_t *me, const qp_camera_request_evt_t *request)
{
    if (!me->inference_ready) {
        reply_status(me, request->request_id, QP_CAMERA_INFER, QP_RESULT_UNAVAILABLE, request->lease_id);
        return;
    }
    inference_result_t measured;
    const ve_result_t result = platform_inference_run(&me->buffer, &measured);
    qp_camera_reply_evt_t *reply = reply_to(request->request_id, QP_CAMERA_INFER,
                                          result_from_driver(result), request->lease_id);
    if (result == VE_OK) {
        measurements_record(MEASURE_PREPROCESS, measured.preprocess_us);
        measurements_record(MEASURE_INVOKE, measured.invoke_us);
        measurements_record(MEASURE_INFERENCE, measured.total_us);
        reply->data.prediction = (inspection_prediction_t){
            .frame_sequence = measured.frame_sequence, .duration_us = measured.total_us,
            .preprocess_us = measured.preprocess_us, .invoke_us = measured.invoke_us,
            .score_scale = 1000U, .peak_score = measured.peak_score_permille,
            .marker_class = measured.class_id, .valid = measured.class_id < INFERENCE_CLASSES,
            .model_used = true,
        };
    }
    QACTIVE_POST(me->controller, &reply->super, me);
}

static QState camera_leased(qp_camera_t * const me, const QEvt * const event)
{
    if (event->sig != QP_CAMERA_REQUEST_SIG) { return Q_SUPER(&QHsm_top); }
    const qp_camera_request_evt_t *request = (const qp_camera_request_evt_t *)event;
    if (request->operation == QP_CAMERA_CAPTURE || request->operation == QP_CAMERA_RECOVER) {
        reply_status(me, request->request_id, request->operation, QP_RESULT_BUSY, 0U);
    } else if (request->lease_id != me->view.sequence) {
        reply_status(me, request->request_id, request->operation, QP_RESULT_INVALID, request->lease_id);
    } else if (request->operation == QP_CAMERA_INFER) {
        infer(me, request);
    } else if (request->operation == QP_CAMERA_RELEASE) {
        const ve_result_t result = camera_frame_release(request->lease_id);
        reply_status(me, request->request_id, QP_CAMERA_RELEASE, result_from_driver(result), request->lease_id);
        if (result == VE_OK) {
            me->view = (inspection_frame_t){0};
            me->buffer = (ve_frame_t){0};
            return Q_TRAN(&camera_available);
        }
    }
    return Q_HANDLED();
}

static QState camera_available(qp_camera_t * const me, const QEvt * const event)
{
    switch (event->sig) {
    case QP_CAM_START_SIG:
        qp_board_camera_enable();
        report_ready(me);
        return Q_HANDLED();
    case QP_CAMERA_REQUEST_SIG: {
        const qp_camera_request_evt_t *request = (const qp_camera_request_evt_t *)event;
        me->request = request->request_id;
        me->operation = request->operation;
        if (me->operation == QP_CAMERA_RECOVER) {
            const ve_result_t prepared = camera_service_config_begin();
            if (prepared == VE_OK) {
                me->camera_ready = false;
                report_ready(me);
                me->config_index = 0U;
                return schedule_setting(me) ? Q_TRAN(&camera_configuring) : Q_HANDLED();
            }
            reply_current(me, result_from_driver(prepared));
        } else if (me->operation == QP_CAMERA_CAPTURE && me->camera_ready) {
            const ve_result_t result = camera_capture_request();
            if (result == VE_OK) {
                me->settle_checks = 0U;
                wait_for(me, CAMERA_CAPTURE_TIMEOUT_MS + 1U);
                return Q_TRAN(&camera_capturing);
            }
            reply_current(me, result_from_driver(result));
        } else {
            reply_current(me, me->operation == QP_CAMERA_CAPTURE ? QP_RESULT_UNAVAILABLE : QP_RESULT_INVALID);
        }
        return Q_HANDLED();
    }
    default:
        return Q_SUPER(&QHsm_top);
    }
}

static QState camera_live(qp_camera_t * const me, const QEvt * const event)
{
    if (event->sig != QP_CAMERA_REQUEST_SIG) { return Q_SUPER(&QHsm_top); }
    const qp_camera_request_evt_t *request = (const qp_camera_request_evt_t *)event;
    reply_status(me, request->request_id, request->operation, QP_RESULT_BUSY, request->lease_id);
    return Q_HANDLED();
}

static QState camera_initial(qp_camera_t * const me, const QEvt * const event)
{
    (void)event;
    return Q_TRAN(&camera_available);
}

void qp_camera_prepare(void)
{
    const ve_result_t sensor = camera_service_init();
    inference_setup_t setup;
    platform_inference_init(&setup);
    camera.camera_ready = sensor == VE_OK;
    camera.inference_ready = setup.init == INFERENCE_OK && setup.allocation == INFERENCE_OK;
    qp_board_camera_boot(camera.camera_ready, camera.inference_ready, g_camera_debug.sensor_error);
}

void qp_camera_start(QActive *controller)
{
    camera.controller = controller;
    QActive_ctor(&camera.super, Q_STATE_CAST(&camera_initial));
    QTimeEvt_ctorX(&camera.timeout, &camera.super, QP_CAM_TIMEOUT_SIG, 0U);
    QTimeEvt_ctorX(&camera.stabilize, &camera.super, QP_CAM_STABILIZE_SIG, 0U);
    qp_board_start_ao(&camera.super, "Camera", CAMERA_PRIORITY, queue, Q_DIM(queue), stack, sizeof(stack));
    QACTIVE_POST(&camera.super, &start, NULL);
}
