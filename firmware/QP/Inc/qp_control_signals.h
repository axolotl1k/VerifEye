#ifndef VERIFEYE_QP_CONTROL_SIGNALS_H
#define VERIFEYE_QP_CONTROL_SIGNALS_H

#include "qp_events.h"

enum {
    QP_ADC_START_SIG = QP_APP_SIG_END,
    QP_ADC_SLOT_SIG,
    QP_ADC_DONE_SIG,
    QP_SAFETY_START_SIG,
    QP_SAFETY_PROBE_SIG,
    QP_BUTTON_EDGE_SIG,
    QP_MODE_DEBOUNCE_SIG,
    QP_TRIGGER_DEBOUNCE_SIG,
    QP_MODE_HOLD_SIG,
    QP_OPERATOR_SIG,
    QP_MOTION_ACTIVE_SIG,
    QP_CAM_START_SIG,
    QP_CAM_READY_SIG,
    QP_CAM_TIMEOUT_SIG,
    QP_CAM_IRQ_SIG,
    QP_CAM_STABILIZE_SIG,
    QP_CAM_CHECK_SIG,
    QP_CAM_SCCB_DONE_SIG,
    QP_CTRL_START_SIG,
    QP_CTRL_PHASE_SIG,
    QP_CTRL_SENSOR_WATCH_SIG,
    QP_CTRL_BEAM_CONFIRM_SIG,
    QP_TEST_START_SIG,
    QP_TEST_UART_SIG,
    QP_TEST_SCAN_SIG,
    QP_TEST_STORE_DONE_SIG,
    QP_TEST_RECORD_SIG,
    QP_CONTROL_SIG_END
};

typedef struct {
    QEvt super;
    uint32_t generation;
    uint16_t raw;
    bool ok;
} qp_adc_done_evt_t;

typedef struct {
    QEvt super;
    uint32_t edge_ms, edge_cycles;
    bool mode, pressed;
} qp_button_edge_evt_t;

typedef struct {
    QEvt super;
    uint32_t sent_cycles;
} qp_stop_probe_evt_t;

typedef enum { QP_OPERATOR_TRIGGER, QP_OPERATOR_MODE_TOGGLE } qp_operator_action_t;

typedef struct {
    QEvt super;
    qp_operator_action_t action;
    uint32_t edge_ms, edge_cycles;
} qp_operator_evt_t;

typedef struct {
    QEvt super;
    bool active;
} qp_motion_active_evt_t;

typedef struct {
    QEvt super;
    bool camera_ready, inference_ready;
} qp_camera_ready_evt_t;

typedef struct {
    QEvt super;
    uint32_t generation;
    uint8_t value;
    bool ok;
} qp_sccb_done_evt_t;

typedef struct {
    QEvt super;
    uint32_t sequence, defect_bytes;
    inspection_outcome_t outcome;
    inspection_error_t error;
} qp_test_record_evt_t;

#endif
