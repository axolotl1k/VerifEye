#include "qp_board.h"
#include "qp_control_signals.h"
#include "qp_diagnostics.h"
#include "measurements.h"
#include "platform_backlight.h"
#include "platform_leds.h"
#include "platform_perf.h"
#include "platform_servo.h"
#include "backlight.h"
#include "servo.h"

enum {
    CONTROL_PRIORITY = 4U, CONTROL_QUEUE_LENGTH = 24U, CONTROL_STACK_WORDS = 1024U,
    BEAM_SETTLE_MS = 100U, BEAM_CONFIRM_MIN_MS = 100U,
    MOTOR_SETTLE_MIN_MS = 500U, SENSOR_MAX_AGE_MS = 20U,
    LIGHT_MANUAL_CALIBRATION = 50U, LIGHT_AUTO = 100U, LIGHT_CAPTURE_MIN = 50U,
    RETRY_WINDOW_MS = 500U, RETRY_PAUSE_MS = 100U, RETRY_MIN_RUN_MS = 100U,
    CAMERA_OPERATION_LIMIT_MS = 1500U,
    SORT_STORAGE_WATCHDOG_MS = 10000U
};

typedef enum { LEND_NONE, LEND_CONSOLE, LEND_STORAGE } lend_t;

typedef struct {
    QActive super;
    QTimeEvt phase, sensor_watch;
    QActive *console, *storage;
    servo_t servo;
    backlight_t backlight;
    inspection_config_t config;
    inspection_record_t record;
    inspection_metrics_t metrics;
    qp_frame_view_t frame;
    app_adc_sample_t adc;
    inspection_state_t state;
    inspection_error_t error;
    storage_result_t storage_status;
    qp_request_id_t serial, camera_id, storage_id, motor_id, snap_id, save_id;
    qp_request_id_t loan_id;
    qp_camera_op_t camera_op;
    qp_storage_op_t storage_op;
    uint32_t motor_generation, phase_due, beam_since, light_due, gate_ms, resumed_ms, retry_ms, fault_ms;
    uint32_t camera_deadline;
    uint16_t ambient;
    uint8_t manual_percent, release_attempts;
    lend_t loan;
    bool phase_armed, storage_loaded, camera_reported, camera_ready, inference_ready;
    bool motor_running, motor_latched, motor_requested, motor_ack_pending;
    bool automatic, sample_seen, beam_known, blocked, armed, beam_candidate;
    bool beam_paused, calibrating, capture_light, camera_retried;
    bool gate_displaced, drive_started, jam_retried, retrying, logged;
    bool fault_log_pending, fault_log_active, remount_tried;
} controller_t;

static controller_t controller;
static QEvtPtr queue[CONTROL_QUEUE_LENGTH];
static StackType_t stack[CONTROL_STACK_WORDS];
static const QEvt start = QEVT_INITIALIZER(QP_CTRL_START_SIG);

QActive * const qp_controller_ao = &controller.super;

static QState ctrl_root(controller_t * const me, const QEvt * const event);
static QState ctrl_boot(controller_t * const me, const QEvt * const event);
static QState ctrl_idle(controller_t * const me, const QEvt * const event);
static QState ctrl_active(controller_t * const me, const QEvt * const event);
static QState ctrl_settling(controller_t * const me, const QEvt * const event);
static QState ctrl_capturing(controller_t * const me, const QEvt * const event);
static QState ctrl_recovering(controller_t * const me, const QEvt * const event);
static QState ctrl_inference(controller_t * const me, const QEvt * const event);
static QState ctrl_sorting(controller_t * const me, const QEvt * const event);
static QState ctrl_snapshot(controller_t * const me, const QEvt * const event);
static QState ctrl_fault(controller_t * const me, const QEvt * const event);

static bool reached(uint32_t now, uint32_t when)
{
    return (int32_t)(now - when) >= 0;
}

static qp_request_id_t request_id(controller_t *me)
{
    if (++me->serial == 0U) { ++me->serial; }
    return me->serial;
}

static void enter_phase(controller_t *me, inspection_state_t state)
{
    (void)QTimeEvt_disarm(&me->phase);
    me->phase_armed = false;
    me->state = state;
}

static void arm_until(controller_t *me, uint32_t due)
{
    if (me->phase_armed && me->phase_due == due) { return; }
    const uint32_t now = platform_perf_ms();
    me->phase_due = due;
    me->phase_armed = true;
    (void)QTimeEvt_rearm(&me->phase, qp_board_ticks(reached(now, due) ? 0U : due - now));
}

static bool phase_elapsed(controller_t *me)
{
    if (!me->phase_armed) { return false; }
    const uint32_t now = platform_perf_ms();
    me->phase_armed = false;
    if (reached(now, me->phase_due)) { return true; }
    arm_until(me, me->phase_due);
    return false;
}

static bool storage_available(const controller_t *me)
{
    return me->storage_status == STORAGE_OK && me->storage_loaded;
}

static bool accept_storage_health(controller_t *me, const qp_storage_health_evt_t *event)
{
    if (!me->storage_loaded || me->storage_status != STORAGE_NO_SPACE ||
        event->result != STORAGE_OK) { return false; }
    me->storage_status = STORAGE_OK;
    return true;
}

static bool resources_quiet(const controller_t *me)
{
    return me->storage_id == 0U && me->camera_id == 0U && me->frame.lease_id == 0U &&
           me->loan == LEND_NONE;
}

static bool sensor_ok(const controller_t *me)
{
    return me->sample_seen && me->adc.ok && platform_perf_ms() - me->adc.sampled_ms <= SENSOR_MAX_AGE_MS;
}

static void show_led(controller_t *me, inspection_led_t led)
{
    platform_leds_set(led == INS_LED_PASS, led == INS_LED_BUSY,
                      led == INS_LED_REJECT || led == INS_LED_FAULT || !storage_available(me));
}

static void motion_active(bool active)
{
    qp_motion_active_evt_t *motion = Q_NEW(qp_motion_active_evt_t, QP_MOTION_ACTIVE_SIG);
    motion->active = active;
    QACTIVE_POST(qp_safety_ao, &motion->super, NULL);
}

static void request_motor(controller_t *me, qp_motor_action_t action)
{
    qp_motor_request_evt_t *request = Q_NEW(qp_motor_request_evt_t, QP_MOTOR_REQUEST_SIG);
    me->motor_id = request_id(me);
    me->motor_ack_pending = action == QP_MOTOR_ACK_STOP;
    me->motor_requested = action == QP_MOTOR_ENABLE;
    request->request_id = me->motor_id;
    request->action = action;
    request->arm_generation = me->motor_generation;
    QACTIVE_POST(qp_safety_ao, &request->super, me);
}

static void set_motor(controller_t *me, bool running)
{
    if (me->motor_ack_pending || (running && (me->motor_generation == 0U || me->motor_latched))) { return; }
    const bool current = me->motor_id != 0U ? me->motor_requested : me->motor_running;
    if (current != running) { request_motor(me, running ? QP_MOTOR_ENABLE : QP_MOTOR_DISABLE); }
}

static void accept_motor(controller_t *me, const qp_motor_state_evt_t *report)
{
    me->motor_running = report->running;
    me->motor_latched = report->stop_latched;
    me->motor_generation = report->arm_generation;
    if (report->request_id == me->motor_id) {
        me->motor_id = 0U;
        me->motor_ack_pending = false;
    }
}

static bool send_camera(controller_t *me, qp_camera_op_t op, qp_lease_id_t lease)
{
    if (me->camera_id != 0U) { return false; }
    qp_camera_request_evt_t *request = Q_NEW_X(qp_camera_request_evt_t, 1U, QP_CAMERA_REQUEST_SIG);
    if (request == NULL) {
        qp_diag_count_drop(&me->super);
        return false;
    }
    const qp_request_id_t id = request_id(me);
    request->request_id = id;
    request->operation = op;
    request->lease_id = lease;
    if (!QACTIVE_POST_X(qp_camera_ao, &request->super, 0U, me)) {
        qp_diag_count_drop(qp_camera_ao);
        return false;
    }
    me->camera_id = id;
    me->camera_op = op;
    me->camera_deadline = platform_perf_ms() + CAMERA_OPERATION_LIMIT_MS;
    return true;
}

static void release_frame(controller_t *me)
{
    if (me->frame.lease_id != 0U && me->loan == LEND_NONE && me->release_attempts < 2U &&
        send_camera(me, QP_CAMERA_RELEASE, me->frame.lease_id)) {
        ++me->release_attempts;
    }
}

static void cancel_camera(controller_t *me)
{
    if (me->camera_id == 0U || me->camera_op == QP_CAMERA_RELEASE) { return; }
    qp_cancel_evt_t *cancel = Q_NEW_X(qp_cancel_evt_t, 1U, QP_CANCEL_SIG);
    if (cancel == NULL) {
        qp_diag_count_drop(&me->super);
        return;
    }
    cancel->request_id = me->camera_id;
    if (!QACTIVE_POST_X(qp_camera_ao, &cancel->super, 0U, me)) {
        qp_diag_count_drop(qp_camera_ao);
    }
}

static bool camera_matches(controller_t *me, const qp_camera_reply_evt_t *reply)
{
    if (me->camera_id != reply->request_id || me->camera_op != reply->operation || me->camera_id == 0U) {
        if (reply->operation == QP_CAMERA_CAPTURE && reply->result == QP_RESULT_OK &&
            reply->lease_id != 0U && me->frame.lease_id == 0U) {
            me->frame = reply->data.capture;
            me->release_attempts = 0U;
            release_frame(me);
        }
        return false;
    }
    if (reply->operation == QP_CAMERA_RELEASE && reply->lease_id != me->frame.lease_id) { return false; }
    me->camera_id = 0U;
    if (reply->operation == QP_CAMERA_CAPTURE && reply->result == QP_RESULT_OK) {
        me->frame = reply->data.capture;
        me->release_attempts = 0U;
    }
    if (reply->operation == QP_CAMERA_RELEASE && reply->result == QP_RESULT_OK &&
        me->frame.lease_id == reply->lease_id) {
        me->frame = (qp_frame_view_t){0};
        me->release_attempts = 0U;
    }
    return true;
}

static bool send_storage(controller_t *me, qp_storage_op_t op, const inspection_record_t *record,
                         const qp_frame_view_t *defect)
{
    if (me->storage == NULL || me->storage_id != 0U) { return false; }
    qp_storage_request_evt_t *request = Q_NEW_X(qp_storage_request_evt_t, 1U, QP_STORAGE_REQUEST_SIG);
    if (request == NULL) {
        qp_diag_count_drop(&me->super);
        return false;
    }
    const qp_request_id_t id = request_id(me);
    request->request_id = id;
    request->operation = op;
    if (op == QP_STORAGE_SORT) {
        request->data.sort.record = *record;
        request->data.sort.defect = defect == NULL ? (qp_frame_view_t){0} : *defect;
    } else if (op == QP_STORAGE_SAVE_SETTINGS || op == QP_STORAGE_LOAD_SETTINGS) {
        request->data.settings = me->config;
    }
    if (!QACTIVE_POST_X(me->storage, &request->super, 0U, me)) {
        qp_diag_count_drop(me->storage);
        return false;
    }
    me->storage_id = id;
    me->storage_op = op;
    if (defect != NULL) {
        me->loan = LEND_STORAGE;
        me->loan_id = id;
    }
    return true;
}

static qp_command_reply_evt_t *command_result(qp_request_id_t id, qp_command_t command, qp_result_t status)
{
    qp_command_reply_evt_t *reply = Q_NEW(qp_command_reply_evt_t, QP_COMMAND_REPLY_SIG);
    reply->request_id = id;
    reply->command = command;
    reply->result = status;
    reply->storage_result = STORAGE_OK;
    return reply;
}

static void reply_code(controller_t *me, qp_request_id_t id, qp_command_t command, qp_result_t result)
{
    if (me->console != NULL) { QACTIVE_POST(me->console, &command_result(id, command, result)->super, me); }
}

static bool storage_matches(controller_t *me, const qp_storage_reply_evt_t *reply)
{
    if (me->storage_id == 0U || reply->request_id != me->storage_id || reply->operation != me->storage_op) {
        return false;
    }
    me->storage_id = 0U;
    if (me->loan == LEND_STORAGE && me->loan_id == reply->request_id &&
        reply->consumed_lease_id == me->frame.lease_id) { me->loan = LEND_NONE; }
    if (reply->operation == QP_STORAGE_LOAD_SETTINGS) {
        me->storage_loaded = true;
        const bool defaults = reply->result == STORAGE_NOT_FOUND || reply->result == STORAGE_INVALID;
        me->storage_status = defaults ? STORAGE_OK : reply->result;
        if (reply->result == STORAGE_OK && inspection_motion_config_valid(&reply->settings) &&
            inspection_beam_config_valid(&reply->settings)) {
            const inspection_config_t defaults = me->config;
            me->config = reply->settings;
            me->config.sensor_calibrated = false;
            if (me->config.motor_settle_ms < MOTOR_SETTLE_MIN_MS) {
                me->config.motor_settle_ms = MOTOR_SETTLE_MIN_MS;
            }
            if (me->config.beam_confirm_ms < BEAM_CONFIRM_MIN_MS) {
                me->config.beam_confirm_ms = BEAM_CONFIRM_MIN_MS;
            }
            me->config.capture_timeout_ms = defaults.capture_timeout_ms;
            me->config.storage_timeout_ms = defaults.storage_timeout_ms;
            me->config.score_scale = defaults.score_scale;
            me->config.min_peak_score = defaults.min_peak_score;
        }
    } else if (reply->operation == QP_STORAGE_REMOUNT || reply->result == STORAGE_IO ||
               reply->result == STORAGE_NO_SPACE || reply->result == STORAGE_CORRUPT ||
               reply->result == STORAGE_READ_ONLY || reply->result == STORAGE_NOT_MOUNTED) {
        me->storage_status = reply->result;
    }
    if (reply->operation == QP_STORAGE_SAVE_SETTINGS && me->save_id != 0U) {
        qp_command_reply_evt_t *result = command_result(me->save_id, QP_CMD_TUNE_SAVE,
                                                    reply->result == STORAGE_OK ? QP_RESULT_OK : QP_RESULT_IO);
        result->storage_result = reply->result;
        me->save_id = 0U;
        QACTIVE_POST(me->console, &result->super, me);
    }
    if (reply->operation == QP_STORAGE_SORT) {
        measurements_flash_write(reply->started_ms, reply->started_cycles, reply->elapsed_cycles);
    }
    return true;
}

static void pause_beam(controller_t *me, uint32_t duration, bool calibrate)
{
    me->beam_paused = true;
    me->calibrating = calibrate;
    me->light_due = platform_perf_ms() + duration;
    me->beam_candidate = false;
    if (calibrate) { me->beam_known = false; }
}

static void update_adc(controller_t *me, const qp_adc_sample_evt_t *sample)
{
    if (me->sample_seen && (int32_t)(sample->sample.sampled_ms - me->adc.sampled_ms) < 0) { return; }
    const uint32_t started = measurements_loop_start(platform_perf_ms());
    me->adc = sample->sample;
    me->sample_seen = true;
    if (!sensor_ok(me)) {
        me->beam_known = false;
        me->armed = false;
    } else {
        if (me->beam_paused && reached(me->adc.sampled_ms, me->light_due) &&
            (!me->capture_light || !me->automatic || me->calibrating)) {
            me->beam_paused = false;
            if (me->calibrating) { me->config.sensor_calibrated = true; }
        }
        if (!me->beam_paused && me->config.sensor_calibrated) {
            const inspection_beam_t beam = inspection_classify_beam(&me->config, me->adc.raw);
            if (beam != INS_BEAM_UNCHANGED) {
                me->blocked = beam == INS_BEAM_BLOCKED;
                me->beam_known = true;
                if (!me->blocked) { me->ambient = me->adc.raw; }
            }
        }
    }
    if (started != 0U) { (void)measurements_task_end(MEASURE_FSM, started); }
}

static void restore_light(controller_t *me)
{
    const bool was_on = me->capture_light;
    me->capture_light = false;
    if (!was_on) { return; }
    if (me->automatic) {
        (void)backlight_set_percent(&me->backlight, LIGHT_AUTO);
        if (me->beam_paused) { pause_beam(me, BEAM_SETTLE_MS, false); }
    } else {
        (void)backlight_set_percent(&me->backlight, me->manual_percent);
        me->config.sensor_calibrated = me->manual_percent == LIGHT_MANUAL_CALIBRATION;
        me->beam_known = false;
        pause_beam(me, BEAM_SETTLE_MS, me->config.sensor_calibrated);
    }
}

static bool enable_capture_light(controller_t *me)
{
    uint8_t percent = LIGHT_AUTO;
    if (me->automatic) {
        const unsigned darkness = me->config.blocked_when_low ? 4095U - me->ambient : me->ambient;
        percent = (uint8_t)(LIGHT_CAPTURE_MIN + (LIGHT_AUTO - LIGHT_CAPTURE_MIN) * darkness / 4095U);
        if (percent != LIGHT_AUTO) { pause_beam(me, 0U, false); }
    } else {
        me->config.sensor_calibrated = false;
        pause_beam(me, me->config.settle_ms, true);
    }
    me->capture_light = true;
    return backlight_set_percent(&me->backlight, percent);
}

static bool apply_tune(controller_t *me, const qp_tune_change_t *change)
{
    inspection_config_t next = me->config;
    switch (change->field) {
    case QP_TUNE_ANGLES:
        next.pass_angle = change->value.angles.pass;
        next.reject_angle = change->value.angles.reject;
        next.neutral_angle = change->value.angles.neutral;
        break;
    case QP_TUNE_BEAM:
        next.block_threshold = change->value.beam.block;
        next.clear_threshold = change->value.beam.clear;
        if (change->value.beam.has_polarity) { next.blocked_when_low = change->value.beam.blocked_when_low; }
        break;
    case QP_TUNE_GATE_HOLD: next.gate_hold_ms = change->value.value; break;
    case QP_TUNE_MOTOR_SETTLE:
        if (change->value.value < MOTOR_SETTLE_MIN_MS) { return false; }
        next.motor_settle_ms = change->value.value;
        break;
    case QP_TUNE_MOTOR_RELEASE: next.motor_release_ms = change->value.value; break;
    case QP_TUNE_LIGHT_SETTLE: next.settle_ms = change->value.value; break;
    case QP_TUNE_JAM_TIMEOUT: next.jam_timeout_ms = change->value.value; break;
    case QP_TUNE_BEAM_CONFIRM:
        if (change->value.value < BEAM_CONFIRM_MIN_MS) { return false; }
        next.beam_confirm_ms = change->value.value;
        break;
    case QP_TUNE_JAM_RETRY:
        if (change->value.value > 1U) { return false; }
        next.jam_retry_enabled = change->value.value != 0U;
        break;
    default: return false;
    }
    if (!inspection_motion_config_valid(&next) || !inspection_beam_config_valid(&next)) { return false; }
    if (change->field == QP_TUNE_BEAM) {
        me->beam_known = false;
        me->armed = false;
    }
    me->config = next;
    return true;
}

static QState handle_command(controller_t * const me, const qp_command_request_evt_t *request)
{
    if (me->console == NULL) { return Q_HANDLED(); }
    const bool idle = me->state == INS_IDLE && me->snap_id == 0U && resources_quiet(me);
    const bool manual = idle && !me->automatic && !me->motor_latched;
    qp_command_reply_evt_t *reply;
    if (request->command == QP_CMD_SNAP) {
        if (manual && me->camera_ready && send_camera(me, QP_CAMERA_CAPTURE, 0U)) {
            me->snap_id = request->request_id;
            return Q_TRAN(&ctrl_snapshot);
        }
        reply_code(me, request->request_id, request->command,
                   manual ? QP_RESULT_UNAVAILABLE : idle ? QP_RESULT_DENIED : QP_RESULT_BUSY);
        return Q_HANDLED();
    }
    if (request->command == QP_CMD_TUNE_SAVE && manual && storage_available(me) &&
        send_storage(me, QP_STORAGE_SAVE_SETTINGS, NULL, NULL)) {
        me->save_id = request->request_id;
        return Q_HANDLED();
    }
    reply = command_result(request->request_id, request->command, QP_RESULT_OK);
    switch (request->command) {
    case QP_CMD_STATUS:
        reply->storage_result = me->storage_status;
        reply->data.status = (qp_inspection_status_t){
            .state = me->state, .error = me->error, .sensor_raw = me->adc.raw,
            .allowed_markers = me->config.allowed_markers,
            .automatic = me->automatic, .beam_calibrated = me->config.sensor_calibrated,
            .beam_known = me->beam_known, .beam_blocked = me->blocked,
            .camera_ready = me->camera_ready, .inference_ready = me->inference_ready,
            .motor_running = me->motor_running
        };
        break;
    case QP_CMD_STATS:
        reply->data.metrics = me->metrics;
        break;
    case QP_CMD_STATS_RESET:
        if (measurements_active()) { reply->result = QP_RESULT_BUSY; }
        else { me->metrics = (inspection_metrics_t){0}; }
        break;
    case QP_CMD_MARKER_SET: {
        if (!manual) { reply->result = QP_RESULT_DENIED; }
        else { me->config.allowed_markers = request->args.allowed_markers; }
        reply->data.allowed_markers = me->config.allowed_markers;
        break;
    }
    case QP_CMD_TUNE_SET:
        if (!manual) { reply->result = QP_RESULT_DENIED; }
        else if (!apply_tune(me, &request->args.tune)) { reply->result = QP_RESULT_INVALID; }
        reply->data.tuning = me->config;
        break;
    case QP_CMD_TUNE_GET:
        reply->data.tuning = me->config;
        break;
    case QP_CMD_TUNE_SAVE:
        reply->result = manual ? QP_RESULT_UNAVAILABLE : QP_RESULT_DENIED;
        reply->storage_result = me->storage_status;
        break;
    case QP_CMD_GATE:
        if (!manual || (me->beam_known && me->blocked) || !storage_available(me)) {
            reply->result = QP_RESULT_DENIED;
        } else if (request->args.gate_angle > 180U) { reply->result = QP_RESULT_INVALID; }
        else if (!servo_set_angle(&me->servo, request->args.gate_angle)) { reply->result = QP_RESULT_IO; }
        break;
    case QP_CMD_LIGHT:
        if (!manual) { reply->result = QP_RESULT_DENIED; }
        else if (request->args.light_percent > LIGHT_AUTO) { reply->result = QP_RESULT_INVALID; }
        else if (!backlight_set_percent(&me->backlight, request->args.light_percent)) { reply->result = QP_RESULT_IO; }
        else {
            me->manual_percent = request->args.light_percent;
            me->config.sensor_calibrated = me->manual_percent == LIGHT_MANUAL_CALIBRATION;
            me->beam_known = false;
            pause_beam(me, BEAM_SETTLE_MS, me->config.sensor_calibrated);
        }
        break;
    default:
        reply->result = QP_RESULT_INVALID;
        break;
    }
    QACTIVE_POST(me->console, &reply->super, me);
    return Q_HANDLED();
}

static QState fail(controller_t * const me, inspection_error_t error)
{
    me->error = error;
    return Q_TRAN(&ctrl_fault);
}

static QState ctrl_root(controller_t * const me, const QEvt * const event)
{
    switch (event->sig) {
    case QP_ADC_SAMPLE_SIG:
        update_adc(me, (const qp_adc_sample_evt_t *)event);
        return Q_HANDLED();
    case QP_MOTOR_STATE_SIG:
        accept_motor(me, (const qp_motor_state_evt_t *)event);
        return me->motor_latched ? fail(me, INS_ERR_STOP) : Q_HANDLED();
    case QP_CAM_READY_SIG: {
        const qp_camera_ready_evt_t *status = (const qp_camera_ready_evt_t *)event;
        me->camera_reported = true;
        me->camera_ready = status->camera_ready;
        me->inference_ready = status->inference_ready;
        return Q_HANDLED();
    }
    case QP_COMMAND_REQUEST_SIG:
        return handle_command(me, (const qp_command_request_evt_t *)event);
    case QP_CAMERA_REPLY_SIG:
        (void)camera_matches(me, (const qp_camera_reply_evt_t *)event);
        release_frame(me);
        return Q_HANDLED();
    case QP_STORAGE_REPLY_SIG:
        (void)storage_matches(me, (const qp_storage_reply_evt_t *)event);
        return Q_HANDLED();
    case QP_STORAGE_HEALTH_SIG:
        (void)accept_storage_health(me, (const qp_storage_health_evt_t *)event);
        return Q_HANDLED();
    default:
        return Q_SUPER(&QHsm_top);
    }
}

static QState ctrl_boot(controller_t * const me, const QEvt * const event)
{
    switch (event->sig) {
    case QP_CTRL_START_SIG:
        if (!send_storage(me, QP_STORAGE_LOAD_SETTINGS, NULL, NULL)) { me->storage_loaded = true; }
        QTimeEvt_armX(&me->sensor_watch, qp_board_ticks(SENSOR_MAX_AGE_MS),
                      qp_board_ticks(SENSOR_MAX_AGE_MS));
        break;
    case QP_CTRL_SENSOR_WATCH_SIG:
        if (!sensor_ok(me)) { return fail(me, INS_ERR_SENSOR); }
        break;
    case QP_STORAGE_REPLY_SIG:
    case QP_CAM_READY_SIG:
    case QP_ADC_SAMPLE_SIG:
        (void)ctrl_root(me, event);
        break;
    default:
        return Q_SUPER(&ctrl_root);
    }
    if (me->storage_loaded && me->camera_reported && sensor_ok(me)) {
        return servo_set_angle(&me->servo, me->config.neutral_angle) ? Q_TRAN(&ctrl_idle) :
               fail(me, INS_ERR_SERVO);
    }
    return Q_HANDLED();
}

static QState begin_inspection(controller_t * const me, uint32_t timestamp)
{
    set_motor(me, false);
    me->record = (inspection_record_t){
        .sequence = me->record.sequence + 1U, .trigger_ms = timestamp,
        .prediction.marker_class = UINT8_MAX,
    };
    me->armed = false;
    me->camera_retried = false;
    if (!me->camera_ready) { return fail(me, INS_ERR_CAMERA_UNAVAILABLE); }
    if (!me->inference_ready) { return fail(me, INS_ERR_INFERENCE_UNAVAILABLE); }
    if (!storage_available(me)) { return fail(me, INS_ERR_STORAGE); }
    if (me->config.allowed_markers == 0U) { return fail(me, INS_ERR_POLICY); }
    if (!enable_capture_light(me)) { return fail(me, INS_ERR_LIGHT); }
    return Q_TRAN(&ctrl_settling);
}

static bool evaluate_idle(controller_t *me, bool sample_received)
{
    const bool clear = me->beam_known && !me->blocked && !me->beam_paused;
    if (clear) { me->armed = true; }
    const bool candidate = me->automatic && me->armed && me->beam_known && me->blocked &&
                           !me->beam_paused && resources_quiet(me);
    if (candidate && !me->beam_candidate) { me->beam_since = me->adc.sampled_ms; }
    me->beam_candidate = candidate;
    const bool confirmed = sample_received && candidate &&
                           me->adc.sampled_ms - me->beam_since >= me->config.beam_confirm_ms &&
                           inspection_classify_beam(&me->config, me->adc.raw) == INS_BEAM_BLOCKED;
    set_motor(me, !confirmed && me->automatic && sensor_ok(me) && (clear || candidate) &&
                 storage_available(me) && me->camera_ready && me->inference_ready &&
                 me->config.allowed_markers != 0U && resources_quiet(me));
    return confirmed;
}

static QState ctrl_idle(controller_t * const me, const QEvt * const event)
{
    switch (event->sig) {
    case Q_ENTRY_SIG:
        enter_phase(me, INS_IDLE);
        show_led(me, INS_LED_IDLE);
        (void)evaluate_idle(me, false);
        return Q_HANDLED();
    case Q_EXIT_SIG:
        me->beam_candidate = false;
        return Q_HANDLED();
    case QP_CTRL_SENSOR_WATCH_SIG:
        if (!sensor_ok(me)) { return fail(me, INS_ERR_SENSOR); }
        (void)evaluate_idle(me, false);
        return Q_HANDLED();
    case QP_ADC_SAMPLE_SIG:
        update_adc(me, (const qp_adc_sample_evt_t *)event);
        if (!sensor_ok(me)) { return fail(me, INS_ERR_SENSOR); }
        if (evaluate_idle(me, true)) {
            measurements_reaction(MEASURE_BEAM_SAMPLE, me->adc.sampled_ms, me->adc.sampled_cycles);
            return begin_inspection(me, me->beam_since);
        }
        return Q_HANDLED();
    case QP_OPERATOR_SIG: {
        const qp_operator_evt_t *button = (const qp_operator_evt_t *)event;
        if (!sensor_ok(me) || !resources_quiet(me)) { return Q_HANDLED(); }
        if (button->action == QP_OPERATOR_MODE_TOGGLE) {
            const bool automatic = !me->automatic;
            if (!backlight_set_percent(&me->backlight, automatic ? LIGHT_AUTO : 0U)) {
                return fail(me, INS_ERR_LIGHT);
            }
            me->automatic = automatic;
            me->manual_percent = 0U;
            me->armed = false;
            me->config.sensor_calibrated = false;
            pause_beam(me, BEAM_SETTLE_MS, automatic);
            (void)evaluate_idle(me, false);
        } else if (!me->automatic) {
            return begin_inspection(me, button->edge_ms);
        }
        return Q_HANDLED();
    }
    default:
        return Q_SUPER(&ctrl_root);
    }
}

static QState ctrl_active(controller_t * const me, const QEvt * const event)
{
    switch (event->sig) {
    case Q_ENTRY_SIG:
        motion_active(true);
        show_led(me, INS_LED_BUSY);
        return Q_HANDLED();
    case Q_EXIT_SIG:
        motion_active(false);
        return Q_HANDLED();
    case QP_ADC_SAMPLE_SIG:
    case QP_CTRL_SENSOR_WATCH_SIG:
        if (event->sig == QP_ADC_SAMPLE_SIG) { update_adc(me, (const qp_adc_sample_evt_t *)event); }
        return sensor_ok(me) ? Q_HANDLED() : fail(me, INS_ERR_SENSOR);
    default:
        return Q_SUPER(&ctrl_root);
    }
}

static QState ctrl_settling(controller_t * const me, const QEvt * const event)
{
    switch (event->sig) {
    case Q_ENTRY_SIG: {
        enter_phase(me, INS_LIGHT_PREPARE);
        const uint32_t wait = me->automatic && me->config.motor_settle_ms > me->config.settle_ms ?
                              me->config.motor_settle_ms : me->config.settle_ms;
        arm_until(me, platform_perf_ms() + wait);
        return Q_HANDLED();
    }
    case QP_CTRL_PHASE_SIG:
        if (!phase_elapsed(me)) { return Q_HANDLED(); }
        if (!sensor_ok(me)) { return fail(me, INS_ERR_SENSOR); }
        if (!me->beam_known && !me->automatic && me->beam_paused && me->calibrating) {
            arm_until(me, platform_perf_ms() + APP_ADC_PERIOD_MS);
            return Q_HANDLED();
        }
        if (!me->beam_known) { return fail(me, INS_ERR_SENSOR_UNCALIBRATED); }
        return send_camera(me, QP_CAMERA_CAPTURE, 0U) ? Q_TRAN(&ctrl_capturing) :
               fail(me, INS_ERR_CAMERA);
    default:
        return Q_SUPER(&ctrl_active);
    }
}

static QState ctrl_capturing(controller_t * const me, const QEvt * const event)
{
    switch (event->sig) {
    case Q_ENTRY_SIG:
        enter_phase(me, INS_CAPTURE_WAIT);
        arm_until(me, platform_perf_ms() + me->config.capture_timeout_ms);
        return Q_HANDLED();
    case QP_CTRL_PHASE_SIG:
        return phase_elapsed(me) ? fail(me, INS_ERR_CAPTURE_TIMEOUT) : Q_HANDLED();
    case QP_CAMERA_REPLY_SIG: {
        const qp_camera_reply_evt_t *reply = (const qp_camera_reply_evt_t *)event;
        if (!camera_matches(me, reply)) { return Q_HANDLED(); }
        if (reply->result == QP_RESULT_TIMEOUT ||
            (reply->result == QP_RESULT_OK && (int32_t)(me->frame.frame.captured_ms - me->phase_due) > 0)) {
            return fail(me, INS_ERR_CAPTURE_TIMEOUT);
        }
        if (reply->result != QP_RESULT_OK || me->frame.lease_id == 0U ||
            !inspection_frame_valid(&me->frame.frame, false)) { return fail(me, INS_ERR_CAMERA); }
        if (reply->uniform) {
            if (me->camera_retried) { return fail(me, INS_ERR_CAMERA); }
            me->camera_retried = true;
            release_frame(me);
            return Q_TRAN(&ctrl_recovering);
        }
        if (me->automatic) { restore_light(me); }
        return send_camera(me, QP_CAMERA_INFER, me->frame.lease_id) ? Q_TRAN(&ctrl_inference) :
               fail(me, INS_ERR_INFERENCE);
    }
    default:
        return Q_SUPER(&ctrl_active);
    }
}

static QState ctrl_recovering(controller_t * const me, const QEvt * const event)
{
    switch (event->sig) {
    case Q_ENTRY_SIG:
        enter_phase(me, INS_CAMERA_RECOVER);
        arm_until(me, platform_perf_ms() + CAMERA_OPERATION_LIMIT_MS);
        return Q_HANDLED();
    case QP_CTRL_PHASE_SIG:
        return phase_elapsed(me) ? fail(me, INS_ERR_CAMERA) : Q_HANDLED();
    case QP_CAMERA_REPLY_SIG: {
        const qp_camera_reply_evt_t *reply = (const qp_camera_reply_evt_t *)event;
        if (!camera_matches(me, reply)) { return Q_HANDLED(); }
        if (reply->result != QP_RESULT_OK) {
            return fail(me, reply->operation == QP_CAMERA_RELEASE ? INS_ERR_RELEASE : INS_ERR_CAMERA);
        }
        if (reply->operation == QP_CAMERA_RELEASE) {
            return send_camera(me, QP_CAMERA_RECOVER, 0U) ? Q_HANDLED() : fail(me, INS_ERR_CAMERA);
        }
        return Q_TRAN(&ctrl_settling);
    }
    default:
        return Q_SUPER(&ctrl_active);
    }
}

static QState ctrl_inference(controller_t * const me, const QEvt * const event)
{
    switch (event->sig) {
    case Q_ENTRY_SIG:
        enter_phase(me, INS_INFER);
        arm_until(me, platform_perf_ms() + CAMERA_OPERATION_LIMIT_MS);
        return Q_HANDLED();
    case QP_CTRL_PHASE_SIG:
        return phase_elapsed(me) ? fail(me, INS_ERR_INFERENCE) : Q_HANDLED();
    case QP_CAMERA_REPLY_SIG: {
        const qp_camera_reply_evt_t *reply = (const qp_camera_reply_evt_t *)event;
        if (!camera_matches(me, reply)) { return Q_HANDLED(); }
        if (reply->result != QP_RESULT_OK || reply->lease_id != me->frame.lease_id ||
            !inspection_prediction_valid(&me->config, &me->frame.frame, &reply->data.prediction, false)) {
            return fail(me, reply->result == QP_RESULT_UNAVAILABLE ? INS_ERR_INFERENCE_UNAVAILABLE :
                        INS_ERR_INFERENCE);
        }
        me->record.prediction = reply->data.prediction;
        me->record.outcome = inspection_classify_prediction(&me->config, &me->record.prediction);
        return Q_TRAN(&ctrl_sorting);
    }
    default:
        return Q_SUPER(&ctrl_active);
    }
}

static bool position_gate(controller_t *me)
{
    const bool passed = me->record.outcome == INS_PASS;
    if (!servo_set_angle(&me->servo, passed ? me->config.pass_angle : me->config.reject_angle)) { return false; }
    me->gate_displaced = true;
    me->gate_ms = platform_perf_ms();
    me->record.completed_ms = me->gate_ms;
    me->drive_started = false;
    me->retrying = false;
    me->jam_retried = false;
    me->logged = false;
    show_led(me, passed ? INS_LED_PASS : INS_LED_REJECT);
    return true;
}

static QState progress_sort(controller_t * const me)
{
    const uint32_t now = platform_perf_ms();
    const uint32_t elapsed = now - me->gate_ms;
    if (me->camera_id != 0U && me->camera_op == QP_CAMERA_RELEASE && reached(now, me->camera_deadline)) {
        return fail(me, INS_ERR_RELEASE);
    }
    release_frame(me);
    if (!me->logged && elapsed >= me->config.storage_timeout_ms) { return fail(me, INS_ERR_STORAGE); }
    if (me->gate_displaced &&
        (elapsed >= me->config.jam_timeout_ms && (!me->beam_known || me->blocked || me->beam_paused))) {
        return fail(me, INS_ERR_CONVEYOR_JAM);
    }

    if (me->gate_displaced && elapsed >= me->config.gate_hold_ms && me->beam_known && !me->beam_paused) {
        if (me->automatic) {
            const uint32_t remaining = elapsed < me->config.jam_timeout_ms ? me->config.jam_timeout_ms - elapsed : 0U;
            if (me->retrying && now - me->retry_ms >= RETRY_PAUSE_MS &&
                (!me->blocked || remaining >= RETRY_MIN_RUN_MS)) {
                me->retrying = false;
                me->drive_started = false;
            }
            if (!me->retrying && !me->drive_started) {
                set_motor(me, true);
                me->drive_started = true;
                me->resumed_ms = now;
            }
            if (me->blocked && !me->retrying && me->config.jam_retry_enabled && !me->jam_retried &&
                now - me->resumed_ms >= me->config.motor_release_ms && remaining <= RETRY_WINDOW_MS &&
                remaining >= RETRY_PAUSE_MS + RETRY_MIN_RUN_MS) {
                set_motor(me, false);
                me->jam_retried = true;
                me->retrying = true;
                me->retry_ms = now;
            }
        }
        if (!me->blocked && (!me->automatic ||
            (!me->retrying && now - me->resumed_ms >= me->config.motor_release_ms))) {
            if (!servo_set_angle(&me->servo, me->config.neutral_angle)) { return fail(me, INS_ERR_SERVO); }
            me->gate_displaced = false;
        }
    }

    if (me->gate_displaced || !me->logged || me->frame.lease_id != 0U) {
        if (!me->gate_displaced) { set_motor(me, false); }
        uint32_t due = now + SENSOR_MAX_AGE_MS;
        if (me->gate_displaced && elapsed < me->config.gate_hold_ms) {
            due = me->gate_ms + me->config.gate_hold_ms;
        } else if (me->retrying && now - me->retry_ms < RETRY_PAUSE_MS) {
            due = me->retry_ms + RETRY_PAUSE_MS;
        }
        arm_until(me, due);
        return Q_HANDLED();
    }

    restore_light(me);
    me->armed = true;
    measurements_cycle_complete(me->record.trigger_ms);
    return Q_TRAN(&ctrl_idle);
}

static QState ctrl_sorting(controller_t * const me, const QEvt * const event)
{
    switch (event->sig) {
    case Q_ENTRY_SIG:
        enter_phase(me, INS_SORT);
        arm_until(me, platform_perf_ms());
        return Q_HANDLED();
    case QP_CTRL_PHASE_SIG:
        if (!phase_elapsed(me)) { return Q_HANDLED(); }
        if (me->state == INS_SORT) {
            if (!position_gate(me)) { return fail(me, INS_ERR_SERVO); }
            const qp_frame_view_t *defect = me->record.outcome == INS_REJECT ? &me->frame : NULL;
            if (!send_storage(me, QP_STORAGE_SORT, &me->record, defect)) { return fail(me, INS_ERR_STORAGE); }
            me->state = INS_WAIT_CLEAR;
            me->metrics = (inspection_metrics_t){
                .sequence = me->record.sequence, .capture_us = me->frame.frame.capture_us,
                .vsync_dma_us = me->frame.frame.vsync_dma_us,
                .camera_timing_valid = me->frame.frame.camera_timing_valid,
                .preprocess_us = me->record.prediction.preprocess_us,
                .inference_us = me->record.prediction.invoke_us,
                .inference_timed = me->record.prediction.duration_us != 0U, .available = true,
            };
            if (defect == NULL) { release_frame(me); }
        }
        return progress_sort(me);
    case QP_ADC_SAMPLE_SIG:
        update_adc(me, (const qp_adc_sample_evt_t *)event);
        if (!sensor_ok(me)) { return fail(me, INS_ERR_SENSOR); }
        return me->state == INS_WAIT_CLEAR ? progress_sort(me) : Q_HANDLED();
    case QP_STORAGE_REPLY_SIG: {
        const qp_storage_reply_evt_t *reply = (const qp_storage_reply_evt_t *)event;
        if (!storage_matches(me, reply)) { return Q_HANDLED(); }
        if (reply->result != STORAGE_OK || me->loan == LEND_STORAGE) { return fail(me, INS_ERR_STORAGE); }
        me->logged = true;
        me->metrics.cycle_ms = platform_perf_ms() - me->record.trigger_ms;
        release_frame(me);
        return progress_sort(me);
    }
    case QP_CAMERA_REPLY_SIG: {
        const qp_camera_reply_evt_t *reply = (const qp_camera_reply_evt_t *)event;
        if (!camera_matches(me, reply)) { return Q_HANDLED(); }
        return reply->result == QP_RESULT_OK ? progress_sort(me) : fail(me, INS_ERR_RELEASE);
    }
    default:
        return Q_SUPER(&ctrl_active);
    }
}

static bool consume_frame(controller_t *me, const qp_frame_consumed_evt_t *done)
{
    if (me->loan != LEND_CONSOLE || done->request_id != me->loan_id ||
        done->lease_id != me->frame.lease_id) { return false; }
    me->loan = LEND_NONE;
    release_frame(me);
    return true;
}

static QState ctrl_snapshot(controller_t * const me, const QEvt * const event)
{
    switch (event->sig) {
    case Q_ENTRY_SIG:
        enter_phase(me, INS_IDLE);
        arm_until(me, platform_perf_ms() + me->config.capture_timeout_ms);
        return Q_HANDLED();
    case QP_CTRL_PHASE_SIG:
        if (!phase_elapsed(me)) { return Q_HANDLED(); }
        if (me->snap_id != 0U) {
            reply_code(me, me->snap_id, QP_CMD_SNAP, QP_RESULT_TIMEOUT);
            me->snap_id = 0U;
            cancel_camera(me);
        }
        if (me->loan == LEND_CONSOLE || (me->camera_id != 0U && me->camera_op == QP_CAMERA_RELEASE)) {
            return fail(me, INS_ERR_RELEASE);
        }
        if (me->frame.lease_id != 0U) { release_frame(me); }
        return Q_HANDLED();
    case QP_CAMERA_REPLY_SIG: {
        const qp_camera_reply_evt_t *reply = (const qp_camera_reply_evt_t *)event;
        if (!camera_matches(me, reply)) { return Q_HANDLED(); }
        if (reply->operation == QP_CAMERA_RELEASE) {
            return reply->result == QP_RESULT_OK ? Q_TRAN(&ctrl_idle) : fail(me, INS_ERR_RELEASE);
        }
        if (me->snap_id == 0U) {
            release_frame(me);
            return resources_quiet(me) ? Q_TRAN(&ctrl_idle) : Q_HANDLED();
        }
        const qp_request_id_t id = me->snap_id;
        me->snap_id = 0U;
        if (reply->result != QP_RESULT_OK) {
            reply_code(me, id, QP_CMD_SNAP, reply->result);
            return Q_TRAN(&ctrl_idle);
        }
        qp_command_reply_evt_t *snapshot = command_result(id, QP_CMD_SNAP, QP_RESULT_OK);
        snapshot->data.snap = me->frame;
        if (QACTIVE_POST_X(me->console, &snapshot->super, 0U, me)) {
            me->loan = LEND_CONSOLE;
            me->loan_id = id;
        } else {
            qp_diag_count_drop(me->console);
            release_frame(me);
        }
        arm_until(me, platform_perf_ms() + CAMERA_OPERATION_LIMIT_MS);
        return Q_HANDLED();
    }
    case QP_FRAME_CONSUMED_SIG:
        (void)consume_frame(me, (const qp_frame_consumed_evt_t *)event);
        return Q_HANDLED();
    default:
        return Q_SUPER(&ctrl_root);
    }
}

static void fault_progress(controller_t *me)
{
    release_frame(me);
    if (me->storage_id != 0U || !me->storage_loaded) { return; }
    if (!me->remount_tried && (me->storage_status == STORAGE_IO || me->storage_status == STORAGE_CORRUPT ||
        me->storage_status == STORAGE_READ_ONLY)) {
        me->remount_tried = send_storage(me, QP_STORAGE_REMOUNT, NULL, NULL);
    } else if (me->fault_log_pending && storage_available(me) && resources_quiet(me)) {
        inspection_record_t failure = me->record;
        failure.outcome = INS_ERROR;
        failure.error = me->error;
        failure.completed_ms = me->fault_ms;
        me->fault_log_active = send_storage(me, QP_STORAGE_SORT, &failure, NULL);
        me->fault_log_pending = !me->fault_log_active;
    }
}

static QState clear_fault(controller_t * const me)
{
    if (me->gate_displaced && !servo_set_angle(&me->servo, me->config.neutral_angle)) { return Q_HANDLED(); }
    me->gate_displaced = false;
    me->error = INS_ERR_NONE;
    restore_light(me);
    return Q_TRAN(&ctrl_idle);
}

static QState ctrl_fault(controller_t * const me, const QEvt * const event)
{
    switch (event->sig) {
    case Q_ENTRY_SIG:
        enter_phase(me, INS_FAULT);
        me->fault_ms = platform_perf_ms();
        me->fault_log_pending = true;
        me->fault_log_active = false;
        me->remount_tried = false;
        show_led(me, INS_LED_FAULT);
        set_motor(me, false);
        restore_light(me);
        if (!me->automatic && me->manual_percent != 0U) {
            (void)backlight_set_percent(&me->backlight, 0U);
            me->manual_percent = 0U;
            me->config.sensor_calibrated = false;
            me->beam_known = false;
        }
        if (me->snap_id != 0U) {
            reply_code(me, me->snap_id, QP_CMD_SNAP, QP_RESULT_CANCELED);
            me->snap_id = 0U;
        }
        cancel_camera(me);
        fault_progress(me);
        return Q_HANDLED();
    case QP_MOTOR_STATE_SIG: {
        const qp_motor_state_evt_t *report = (const qp_motor_state_evt_t *)event;
        const bool acknowledged = me->motor_ack_pending && report->request_id == me->motor_id &&
                                  !report->stop_latched;
        accept_motor(me, report);
        return acknowledged ? clear_fault(me) : Q_HANDLED();
    }
    case QP_CTRL_START_SIG:
        if (!send_storage(me, QP_STORAGE_LOAD_SETTINGS, NULL, NULL)) { me->storage_loaded = true; }
        QTimeEvt_armX(&me->sensor_watch, qp_board_ticks(SENSOR_MAX_AGE_MS), qp_board_ticks(SENSOR_MAX_AGE_MS));
        return Q_HANDLED();
    case QP_CAMERA_REPLY_SIG:
        (void)camera_matches(me, (const qp_camera_reply_evt_t *)event);
        fault_progress(me);
        return Q_HANDLED();
    case QP_STORAGE_REPLY_SIG:
        if (storage_matches(me, (const qp_storage_reply_evt_t *)event)) {
            me->fault_log_active = false;
            fault_progress(me);
        }
        return Q_HANDLED();
    case QP_STORAGE_HEALTH_SIG:
        if (accept_storage_health(me, (const qp_storage_health_evt_t *)event)) {
            fault_progress(me);
        }
        return Q_HANDLED();
    case QP_CTRL_SENSOR_WATCH_SIG:
        fault_progress(me);
        return Q_HANDLED();
    case QP_FRAME_CONSUMED_SIG:
        (void)consume_frame(me, (const qp_frame_consumed_evt_t *)event);
        fault_progress(me);
        return Q_HANDLED();
    case QP_OPERATOR_SIG:
        if (((const qp_operator_evt_t *)event)->action == QP_OPERATOR_TRIGGER &&
            resources_quiet(me) && !me->fault_log_active && !me->fault_log_pending &&
            storage_available(me) && sensor_ok(me) && !me->beam_paused &&
            (!me->config.sensor_calibrated || (me->beam_known && !me->blocked))) {
            if (!me->motor_latched) { return clear_fault(me); }
            if (!me->motor_ack_pending) { request_motor(me, QP_MOTOR_ACK_STOP); }
        }
        return Q_HANDLED();
    default:
        return Q_SUPER(&ctrl_root);
    }
}

static QState ctrl_initial(controller_t * const me, const QEvt * const event)
{
    (void)event;
    QActive_subscribe(&me->super, QP_ADC_SAMPLE_SIG);
    return Q_TRAN(&ctrl_boot);
}

void qp_controller_start(QActive *console, QActive *storage)
{
    controller.console = console;
    controller.storage = storage;
    controller.config = inspection_defaults(false, true);
    controller.config.motor_settle_ms = MOTOR_SETTLE_MIN_MS;
    controller.config.beam_confirm_ms = BEAM_CONFIRM_MIN_MS;
    /* A LittleFS commit may span many page programs and sector erases. */
    controller.config.storage_timeout_ms = SORT_STORAGE_WATCHDOG_MS;
    controller.storage_status = STORAGE_NOT_MOUNTED;
    if (!servo_init(&controller.servo, platform_servo_set_pulse_us) ||
        !servo_set_angle(&controller.servo, controller.config.neutral_angle) || !platform_servo_start() ||
        !backlight_init(&controller.backlight, platform_backlight_set_pulse_ticks,
                        platform_backlight_get_period_ticks()) ||
        !backlight_set_percent(&controller.backlight, 0U) || !platform_backlight_start()) {
        qp_board_control_fault();
    }
    QActive_ctor(&controller.super, Q_STATE_CAST(&ctrl_initial));
    QTimeEvt_ctorX(&controller.phase, &controller.super, QP_CTRL_PHASE_SIG, 0U);
    QTimeEvt_ctorX(&controller.sensor_watch, &controller.super, QP_CTRL_SENSOR_WATCH_SIG, 0U);
    qp_board_start_ao(&controller.super, "Controller", CONTROL_PRIORITY, queue, Q_DIM(queue), stack, sizeof(stack));
    QACTIVE_POST(&controller.super, &start, NULL);
}
