#ifndef VERIFEYE_QP_BOARD_H
#define VERIFEYE_QP_BOARD_H

#include "qpc.h"

void qp_board_start(void);
uint32_t qp_board_ticks(uint32_t milliseconds);
void qp_board_start_ao(QActive *ao, const char *name, uint8_t priority, QEvtPtr *queue,
                       uint_fast16_t capacity, StackType_t *stack, uint_fast16_t stack_bytes);

extern QActive * const qp_adc_ao;
void qp_adc_start(void);
void qp_board_adc_enable(void);
bool qp_board_adc_begin(uint32_t generation);
bool qp_board_adc_end(void);
void qp_board_button_irq(void);

#endif
