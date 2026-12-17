#include "qp_diagnostics.h"

#include "platform_perf.h"
#include "qp_control_signals.h"
#include "qsafe.h"

enum { FOUNDATION_POOL_BLOCKS = 24U };

typedef union {
    qp_command_request_evt_t command_request;
    qp_command_reply_evt_t command_reply;
    qp_storage_request_evt_t storage_request;
    qp_storage_reply_evt_t storage_reply;
    qp_camera_request_evt_t camera_request;
    qp_camera_reply_evt_t camera_reply;
    qp_cancel_evt_t cancel;
    qp_frame_consumed_evt_t frame_consumed;
    qp_adc_sample_evt_t adc_sample;
    qp_adc_done_evt_t adc_done;
    qp_button_edge_evt_t button_edge;
    qp_stop_probe_evt_t stop_probe;
    qp_operator_evt_t operator_action;
    qp_motion_active_evt_t motion;
    qp_camera_ready_evt_t camera_ready;
    qp_sccb_done_evt_t sccb_done;
    qp_test_record_evt_t test_record;
    qp_motor_request_evt_t motor_request;
    qp_motor_state_evt_t motor_state;
} qp_foundation_event_t;

static QF_MPOOL_EL(qp_foundation_event_t) event_pool[FOUNDATION_POOL_BLOCKS];

static struct {
    const void *queue;
    qp_queue_stat_t stat;
} queues[QF_MAX_ACTIVE + 1U];

void qp_diag_init_pool(void)
{
    QF_poolInit(event_pool, sizeof(event_pool), sizeof(event_pool[0]));
}

void qp_diag_register(const QActive *ao, const char *name, uint16_t capacity)
{
    const uint8_t priority = ao->prio;
    if (priority == 0U || priority > QF_MAX_ACTIVE || queues[priority].queue != NULL) {
        Q_onError("qp_diag_register", priority);
    }
    queues[priority].stat = (qp_queue_stat_t){ .name = name, .capacity = capacity };
    queues[priority].queue = ao->eQueue;
}

void qp_diag_queue_sent(const void *queue, unsigned long waiting_before)
{
    for (unsigned i = 1U; i <= QF_MAX_ACTIVE; ++i) {
        if (queues[i].queue == queue) {
            const unsigned long waiting = waiting_before + 1U;
            if (waiting > queues[i].stat.peak && waiting <= queues[i].stat.capacity) {
                queues[i].stat.peak = (uint16_t)waiting;
            }
            return;
        }
    }
}

void qp_diag_count_drop(const QActive *ao)
{
    const uint32_t key = platform_perf_lock();
    ++queues[ao->prio].stat.dropped;
    platform_perf_unlock(key);
}

size_t qp_diag_queue_snapshot(qp_queue_stat_t *out, size_t capacity)
{
    const uint32_t key = platform_perf_lock();
    size_t count = 0U;
    for (unsigned i = 1U; i <= QF_MAX_ACTIVE && count < capacity; ++i) {
        if (queues[i].queue != NULL) {
            out[count++] = queues[i].stat;
        }
    }
    platform_perf_unlock(key);
    return count;
}

bool qp_diag_pool_snapshot(uint8_t pool, qp_pool_stat_t *out)
{
    if (pool != 1U) {
        return false;
    }
    const uint32_t key = platform_perf_lock();
    *out = (qp_pool_stat_t){
        .used = QF_getPoolUse(pool),
        .free = QF_getPoolFree(pool),
        .min_free = QF_getPoolMin(pool)
    };
    platform_perf_unlock(key);
    return true;
}
