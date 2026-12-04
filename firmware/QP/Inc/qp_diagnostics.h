#ifndef VERIFEYE_QP_DIAGNOSTICS_H
#define VERIFEYE_QP_DIAGNOSTICS_H

#include "qpc.h"

typedef struct {
    const char *name;
    uint16_t capacity, peak;
    uint32_t dropped;
} qp_queue_stat_t;

typedef struct {
    uint16_t used, free, min_free;
} qp_pool_stat_t;

void qp_diag_init_pool(void);
void qp_diag_register(const QActive *ao, const char *name, uint16_t capacity);
void qp_diag_count_drop(const QActive *ao);
size_t qp_diag_queue_snapshot(qp_queue_stat_t *out, size_t capacity);
bool qp_diag_pool_snapshot(uint8_t pool, qp_pool_stat_t *out);

#endif
