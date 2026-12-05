#include "qp_board.h"
#include "qp_control_signals.h"
#include "measurements.h"
#include "platform_buttons.h"
#include "platform_motor.h"
#include "platform_perf.h"

enum { STOP_PRIORITY = 6U, STOP_QUEUE_LENGTH = 12U, STOP_STACK_WORDS = 512U };

typedef struct {
    uint32_t edge_ms, edge_cycles;
    bool pressed, accepted;
} button_input_t;

typedef struct {
    QActive super;
    QTimeEvt mode_debounce, trigger_debounce, hold;
    QActive *controller;
    button_input_t mode, trigger;
    uint32_t generation, mode_started_ms, mode_started_cycles;
    bool cycling, running, latched;
} safety_t;

static safety_t safety;
static QEvtPtr queue[STOP_QUEUE_LENGTH];
static StackType_t stack[STOP_STACK_WORDS];
static const QEvt start = QEVT_INITIALIZER(QP_SAFETY_START_SIG);

QActive * const qp_safety_ao = &safety.super;

static QState safety_latched(safety_t * const me, const QEvt * const event);
static QState safety_armed(safety_t * const me, const QEvt * const event);

static void next_generation(safety_t *me)
{
    if (++me->generation == 0U) { ++me->generation; }
}

static void report(safety_t *me, qp_request_id_t id, uint32_t at_ms, uint32_t at_cycles)
{
    if (me->controller == NULL) { return; }
    qp_motor_state_evt_t *state = Q_NEW(qp_motor_state_evt_t, QP_MOTOR_STATE_SIG);
    state->request_id = id;
    state->changed_ms = at_ms;
    state->changed_cycles = at_cycles;
    state->arm_generation = me->generation;
    state->running = me->running;
    state->stop_latched = me->latched;
    QACTIVE_POST(me->controller, &state->super, me);
}

static void operator_event(safety_t *me, qp_operator_action_t action, const button_input_t *button)
{
    if (me->controller == NULL ||
        (action == QP_OPERATOR_TRIGGER && (me->mode.pressed || qp_board_button_pressed(true)))) { return; }
    qp_operator_evt_t *request = Q_NEW(qp_operator_evt_t, QP_OPERATOR_SIG);
    request->action = action;
    request->edge_ms = button->edge_ms;
    request->edge_cycles = button->edge_cycles;
    QACTIVE_POST(me->controller, &request->super, me);
}

static void latch(safety_t *me)
{
    if (me->latched) { return; }
    platform_motor_latch_stop(me->mode_started_ms, me->mode_started_cycles);
    me->latched = true;
    me->running = false;
    next_generation(me);
    platform_motor_stop_t stopped;
    if (platform_motor_take_stop(&stopped)) {
        qp_board_trace_stop();
        measurements_reaction_at(MEASURE_STOP, stopped.edge_ms, stopped.edge_cycles,
                                 stopped.stopped_ms, stopped.stopped_cycles);
        report(me, 0U, stopped.stopped_ms, stopped.stopped_cycles);
    } else {
        report(me, 0U, platform_perf_ms(), platform_perf_cycles());
    }
}

static void check_hold(safety_t *me, uint32_t now)
{
    if (me->mode.pressed && me->mode.accepted &&
        (me->cycling || now - me->mode_started_ms >= APP_MODE_STOP_HOLD_MS)) {
        latch(me);
    }
}

static void settle_input(safety_t *me, bool mode, uint32_t now)
{
    button_input_t *button = mode ? &me->mode : &me->trigger;
    if (now - button->edge_ms < PLATFORM_BUTTON_DEBOUNCE_MS) { return; }
    if (mode && !button->pressed) {
        if (button->accepted && !me->latched && !me->cycling) {
            operator_event(me, QP_OPERATOR_MODE_TOGGLE, button);
        }
        (void)QTimeEvt_disarm(&me->hold);
    }
    if (button->pressed && !button->accepted) {
        if (mode) {
            me->mode_started_ms = button->edge_ms;
            me->mode_started_cycles = button->edge_cycles;
            (void)QTimeEvt_rearm(&me->hold, qp_board_ticks(APP_MODE_STOP_HOLD_MS - PLATFORM_BUTTON_DEBOUNCE_MS));
        } else {
            measurements_reaction(MEASURE_TRIGGER, button->edge_ms, button->edge_cycles);
            operator_event(me, QP_OPERATOR_TRIGGER, button);
        }
    }
    button->accepted = button->pressed;
    if (mode) { check_hold(me, now); }
}

static void edge_received(safety_t *me, const qp_button_edge_evt_t *edge)
{
    button_input_t *button = edge->mode ? &me->mode : &me->trigger;
    if (button->pressed && !edge->pressed) { settle_input(me, edge->mode, edge->edge_ms); }
    button->pressed = edge->pressed;
    button->edge_ms = edge->edge_ms;
    button->edge_cycles = edge->edge_cycles;
    QTimeEvt *debounce = edge->mode ? &me->mode_debounce : &me->trigger_debounce;
    (void)QTimeEvt_rearm(debounce, qp_board_ticks(PLATFORM_BUTTON_DEBOUNCE_MS));
}

static QState safety_active(safety_t * const me, const QEvt * const event)
{
    const bool was_latched = me->latched;
    switch (event->sig) {
    case QP_SAFETY_START_SIG:
        platform_motor_set_enabled(false);
        me->trigger.pressed = qp_board_button_pressed(false);
        me->trigger.accepted = me->trigger.pressed;
        me->mode.pressed = qp_board_button_pressed(true);
        if (me->mode.pressed) {
            me->mode.accepted = true;
            me->mode_started_ms = platform_perf_ms();
            me->mode_started_cycles = platform_perf_cycles();
            latch(me);
        } else {
            report(me, 0U, platform_perf_ms(), platform_perf_cycles());
        }
        qp_board_enable_buttons();
        break;
    case QP_SAFETY_PROBE_SIG:
        qp_board_trace_probe(((const qp_stop_probe_evt_t *)event)->sent_cycles);
        break;
    case QP_BUTTON_EDGE_SIG: {
        const qp_button_edge_evt_t *edge = (const qp_button_edge_evt_t *)event;
        if (edge->mode) { qp_board_trace_mode(edge->edge_cycles); }
        edge_received(me, edge);
        break;
    }
    case QP_MODE_DEBOUNCE_SIG:
    case QP_TRIGGER_DEBOUNCE_SIG: {
        const bool mode = event->sig == QP_MODE_DEBOUNCE_SIG;
        const button_input_t *button = mode ? &me->mode : &me->trigger;
        const uint32_t now = platform_perf_ms();
        const uint32_t elapsed = now - button->edge_ms;
        if (elapsed < PLATFORM_BUTTON_DEBOUNCE_MS) {
            QTimeEvt *debounce = mode ? &me->mode_debounce : &me->trigger_debounce;
            (void)QTimeEvt_rearm(debounce, qp_board_ticks(PLATFORM_BUTTON_DEBOUNCE_MS - elapsed));
        } else {
            settle_input(me, mode, now);
        }
        break;
    }
    case QP_MODE_HOLD_SIG:
        if (me->mode.pressed && me->mode.accepted) {
            const uint32_t now = platform_perf_ms();
            const uint32_t elapsed = now - me->mode_started_ms;
            if (!me->cycling && elapsed < APP_MODE_STOP_HOLD_MS) {
                (void)QTimeEvt_rearm(&me->hold, qp_board_ticks(APP_MODE_STOP_HOLD_MS - elapsed));
            } else {
                check_hold(me, now);
            }
        }
        break;
    case QP_MOTION_ACTIVE_SIG:
        me->cycling = ((const qp_motion_active_evt_t *)event)->active;
        check_hold(me, platform_perf_ms());
        break;
    default:
        return Q_SUPER(&QHsm_top);
    }
    return !was_latched && me->latched ? Q_TRAN(&safety_latched) : Q_HANDLED();
}

static QState safety_armed(safety_t * const me, const QEvt * const event)
{
    if (event->sig != QP_MOTOR_REQUEST_SIG) { return Q_SUPER(&safety_active); }
    const qp_motor_request_evt_t *request = (const qp_motor_request_evt_t *)event;
    if (request->action == QP_MOTOR_DISABLE ||
        (request->action == QP_MOTOR_ENABLE && request->arm_generation == me->generation)) {
        me->running = request->action == QP_MOTOR_ENABLE;
        platform_motor_set_enabled(me->running);
    }
    report(me, request->request_id, platform_perf_ms(), platform_perf_cycles());
    return Q_HANDLED();
}

static QState safety_latched(safety_t * const me, const QEvt * const event)
{
    if (event->sig != QP_MOTOR_REQUEST_SIG) { return Q_SUPER(&safety_active); }
    const qp_motor_request_evt_t *request = (const qp_motor_request_evt_t *)event;
    const bool acknowledge = request->action == QP_MOTOR_ACK_STOP &&
                             request->arm_generation == me->generation &&
                             !me->mode.pressed && !qp_board_button_pressed(true);
    if (acknowledge) {
        platform_motor_acknowledge_stop();
        me->latched = false;
        next_generation(me);
    }
    report(me, request->request_id, platform_perf_ms(), platform_perf_cycles());
    return acknowledge ? Q_TRAN(&safety_armed) : Q_HANDLED();
}

static QState safety_initial(safety_t * const me, const QEvt * const event)
{
    (void)event;
    return Q_TRAN(&safety_armed);
}

void qp_safety_start(QActive *controller)
{
    safety.controller = controller;
    safety.generation = 1U;
    QActive_ctor(&safety.super, Q_STATE_CAST(&safety_initial));
    QTimeEvt_ctorX(&safety.mode_debounce, &safety.super, QP_MODE_DEBOUNCE_SIG, 0U);
    QTimeEvt_ctorX(&safety.trigger_debounce, &safety.super, QP_TRIGGER_DEBOUNCE_SIG, 0U);
    QTimeEvt_ctorX(&safety.hold, &safety.super, QP_MODE_HOLD_SIG, 0U);
    qp_board_start_ao(&safety.super, "STOP", STOP_PRIORITY, queue, Q_DIM(queue), stack, sizeof(stack));
    QACTIVE_POST(&safety.super, &start, NULL);
}
