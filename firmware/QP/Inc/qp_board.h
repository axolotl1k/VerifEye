#ifndef VERIFEYE_QP_BOARD_H
#define VERIFEYE_QP_BOARD_H

#include "qpc.h"
#include "ov5640.h"

void qp_board_start(void);
uint32_t qp_board_ticks(uint32_t milliseconds);
void qp_board_start_ao(QActive *ao, const char *name, uint8_t priority, QEvtPtr *queue,
                       uint_fast16_t capacity, StackType_t *stack, uint_fast16_t stack_bytes);

extern QActive * const qp_adc_ao;
void qp_adc_start(void);
void qp_board_adc_enable(void);
bool qp_board_adc_begin(uint32_t generation);
bool qp_board_adc_end(void);

extern QActive * const qp_safety_ao;
void qp_safety_start(QActive *controller);
void qp_safety_button_irq(void);
void qp_board_enable_buttons(void);
bool qp_board_button_pressed(bool mode);
void qp_board_trace_stop(void);
void qp_board_trace_mode(uint32_t edge_cycles);
void qp_board_trace_probe(uint32_t sent_cycles);

extern QActive * const qp_camera_ao;
void qp_camera_prepare(void);
void qp_camera_start(QActive *controller);
void qp_board_camera_enable(void);
void qp_board_camera_irq(void);
void qp_board_camera_boot(bool sensor_ready, bool inference_ready, uint32_t sensor_error);
bool qp_board_sccb_start(const ov5640_config_step_t *setting, uint32_t generation);
void qp_board_sccb_abort(void);

extern QActive * const qp_controller_ao;
void qp_controller_start(QActive *console, QActive *storage);
void qp_board_control_fault(void);

extern QActive * const qp_test_console_ao, * const qp_test_storage_ao;
void qp_test_peers_start(void);
void qp_board_test_uart_enable(void);
void qp_board_button_irq(void);

#endif
