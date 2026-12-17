#include "qp_control_signals.h"
#include "qp_board.h"
#include "qp_diagnostics.h"
#include "measurements.h"
#include "platform_perf.h"

enum { ADC_PRIORITY = 5U, ADC_QUEUE_LENGTH = 8U, ADC_STACK_WORDS = 384U };

typedef struct {
    QActive super;
    QTimeEvt slot;
    uint32_t generation;
    app_adc_sample_t sample;
    uint32_t started;
} adc_t;

static adc_t adc;
static QEvtPtr queue[ADC_QUEUE_LENGTH];
static StackType_t stack[ADC_STACK_WORDS];
static const QEvt start = QEVT_INITIALIZER(QP_ADC_START_SIG);

QActive * const qp_adc_ao = &adc.super;

static QState adc_idle(adc_t * const me, const QEvt * const event);

static void publish(adc_t *me, uint16_t raw, bool ok)
{
    me->sample.sampled_cycles = measurements_adc_end(me->started);
    me->sample.raw = raw;
    me->sample.ok = ok;
    qp_adc_sample_evt_t *report = Q_NEW_X(qp_adc_sample_evt_t, 4U, QP_ADC_SAMPLE_SIG);
    if (report == NULL) {
        qp_diag_count_drop(&me->super);
        return;
    }
    report->sample = me->sample;
    QACTIVE_PUBLISH(&report->super, me);
}

static bool begin_sample(adc_t *me)
{
    if (++me->generation == 0U) { ++me->generation; }
    me->sample.sampled_ms = platform_perf_ms();
    me->started = measurements_adc_start(me->sample.sampled_ms);
    if (qp_board_adc_begin(me->generation)) { return true; }
    (void)qp_board_adc_end();
    publish(me, 0U, false);
    return false;
}

static QState adc_waiting(adc_t * const me, const QEvt * const event)
{
    switch (event->sig) {
    case QP_ADC_DONE_SIG: {
        const qp_adc_done_evt_t *done = (const qp_adc_done_evt_t *)event;
        if (done->generation != me->generation) { return Q_HANDLED(); }
        const bool stopped = qp_board_adc_end();
        publish(me, done->raw, stopped && done->ok && done->raw <= 4095U);
        return Q_TRAN(&adc_idle);
    }
    case QP_ADC_SLOT_SIG:
        (void)qp_board_adc_end();
        publish(me, 0U, false);
        return begin_sample(me) ? Q_HANDLED() : Q_TRAN(&adc_idle);
    default:
        return Q_SUPER(&QHsm_top);
    }
}

static QState adc_idle(adc_t * const me, const QEvt * const event)
{
    switch (event->sig) {
    case QP_ADC_START_SIG:
        qp_board_adc_enable();
        QTimeEvt_armX(&me->slot, qp_board_ticks(APP_ADC_PERIOD_MS),
                      qp_board_ticks(APP_ADC_PERIOD_MS));
        return Q_HANDLED();
    case QP_ADC_SLOT_SIG:
        return begin_sample(me) ? Q_TRAN(&adc_waiting) : Q_HANDLED();
    default:
        return Q_SUPER(&QHsm_top);
    }
}

static QState adc_initial(adc_t * const me, const QEvt * const event)
{
    (void)event;
    return Q_TRAN(&adc_idle);
}

void qp_adc_start(void)
{
    QActive_ctor(&adc.super, Q_STATE_CAST(&adc_initial));
    QTimeEvt_ctorX(&adc.slot, &adc.super, QP_ADC_SLOT_SIG, 0U);
    qp_board_start_ao(&adc.super, "ADC", ADC_PRIORITY, queue, Q_DIM(queue), stack, sizeof(stack));
    QACTIVE_POST(&adc.super, &start, NULL);
}
