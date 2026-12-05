#include "qp_io_private.h"
#include "freertos_startup.h"

enum { STORAGE_ID = 1U };

typedef struct {
    QActive super;
    qp_request_id_t save_command;
    inspection_config_t config;
} test_controller_t;

static test_controller_t controller;
static QEvtPtr queue[8];
static StackType_t stack[512];

static void settings_request(test_controller_t *me, qp_storage_op_t operation)
{
    qp_storage_request_evt_t *request = Q_NEW(qp_storage_request_evt_t, QP_STORAGE_REQUEST_SIG);
    request->request_id = STORAGE_ID;
    request->operation = operation;
    request->data.settings = me->config;
    QACTIVE_POST(qp_storage_ao, &request->super, me);
}

static void command_reply(test_controller_t *me, const qp_command_request_evt_t *request)
{
    if (request->command == QP_CMD_TUNE_SAVE && me->save_command == 0U) {
        me->save_command = request->request_id;
        settings_request(me, QP_STORAGE_SAVE_SETTINGS);
        return;
    }
    qp_command_reply_evt_t *reply = Q_NEW(qp_command_reply_evt_t, QP_COMMAND_REPLY_SIG);
    reply->request_id = request->request_id;
    reply->command = request->command;
    reply->result = QP_RESULT_OK;
    reply->storage_result = STORAGE_OK;
    switch (request->command) {
    case QP_CMD_STATUS:
        reply->data.status = (qp_inspection_status_t){.state = INS_IDLE};
        break;
    case QP_CMD_TUNE_GET:
        reply->data.tuning = me->config;
        break;
    case QP_CMD_MARKER_SET:
        me->config.allowed_markers = request->args.allowed_markers;
        reply->data.allowed_markers = me->config.allowed_markers;
        break;
    default:
        reply->result = QP_RESULT_UNAVAILABLE;
        break;
    }
    QACTIVE_POST(qp_console_ao, &reply->super, me);
}

static QState ready(test_controller_t * const me, const QEvt * const event)
{
    switch (event->sig) {
    case QP_IO_START_SIG:
        settings_request(me, QP_STORAGE_LOAD_SETTINGS);
        return Q_HANDLED();
    case QP_COMMAND_REQUEST_SIG:
        command_reply(me, (const qp_command_request_evt_t *)event);
        return Q_HANDLED();
    case QP_STORAGE_REPLY_SIG: {
        const qp_storage_reply_evt_t *result = (const qp_storage_reply_evt_t *)event;
        if (result->request_id != STORAGE_ID) { return Q_HANDLED(); }
        if (result->operation == QP_STORAGE_LOAD_SETTINGS && result->result == STORAGE_OK) {
            me->config = result->settings;
        } else if (result->operation == QP_STORAGE_SAVE_SETTINGS && me->save_command != 0U) {
            qp_command_reply_evt_t *reply = Q_NEW(qp_command_reply_evt_t, QP_COMMAND_REPLY_SIG);
            reply->request_id = me->save_command;
            reply->command = QP_CMD_TUNE_SAVE;
            reply->result = result->result == STORAGE_OK ? QP_RESULT_OK : QP_RESULT_IO;
            reply->storage_result = result->result;
            me->save_command = 0U;
            QACTIVE_POST(qp_console_ao, &reply->super, me);
        }
        return Q_HANDLED();
    }
    default: return Q_SUPER(&QHsm_top);
    }
}

static QState initial(test_controller_t * const me, const QEvt * const event)
{
    (void)event;
    return Q_TRAN(&ready);
}

void qp_io_test_start(void)
{
    static const QEvt start = QEVT_INITIALIZER(QP_IO_START_SIG);
    controller.config = (inspection_config_t){
        .block_threshold = 3000U, .clear_threshold = 2200U, .pass_angle = INS_GATE_OFF_DEG,
        .reject_angle = INS_GATE_ON_DEG, .neutral_angle = INS_GATE_OFF_DEG, .gate_hold_ms = 300U,
        .motor_settle_ms = 100U, .motor_release_ms = 300U, .settle_ms = 100U,
        .jam_timeout_ms = 2500U, .beam_confirm_ms = 40U, .jam_retry_enabled = true,
    };
    QActive_ctor(&controller.super, Q_STATE_CAST(&initial));
    qp_io_start_ao(&controller.super, "ConsoleTestPeer", 4U, queue, Q_DIM(queue), stack, sizeof(stack));
    qp_io_start(&controller.super);
    QACTIVE_POST(&controller.super, &start, NULL);
}

void freertos_probe_context_switch(void)
{
    /* The I/O fixture has no STOP active object. */
}
