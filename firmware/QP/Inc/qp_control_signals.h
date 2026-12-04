#ifndef VERIFEYE_QP_CONTROL_SIGNALS_H
#define VERIFEYE_QP_CONTROL_SIGNALS_H

#include "qp_events.h"

enum {
    QP_ADC_START_SIG = QP_APP_SIG_END,
    QP_ADC_SLOT_SIG,
    QP_ADC_DONE_SIG,
    QP_CONTROL_SIG_END
};

typedef struct {
    QEvt super;
    uint32_t generation;
    uint16_t raw;
    bool ok;
} qp_adc_done_evt_t;

#endif
