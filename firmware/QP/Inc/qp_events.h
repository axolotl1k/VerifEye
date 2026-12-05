#ifndef VERIFEYE_QP_EVENTS_H
#define VERIFEYE_QP_EVENTS_H

#include "qpc.h"
#include "app.h"
#include "inspection.h"
#include "platform_storage.h"

typedef enum {
    QP_ADC_SAMPLE_SIG = Q_USER_SIG,
    QP_MAX_PUB_SIG,
    QP_COMMAND_REQUEST_SIG = QP_MAX_PUB_SIG,
    QP_COMMAND_REPLY_SIG,
    QP_STORAGE_REQUEST_SIG,
    QP_STORAGE_REPLY_SIG,
    QP_CAMERA_REQUEST_SIG,
    QP_CAMERA_REPLY_SIG,
    QP_CANCEL_SIG,
    QP_FRAME_CONSUMED_SIG,
    QP_MOTOR_REQUEST_SIG,
    QP_MOTOR_STATE_SIG,
    QP_STORAGE_HEALTH_SIG,
    QP_APP_SIG_END
} qp_app_signal_t;

typedef uint32_t qp_request_id_t;
typedef uint32_t qp_lease_id_t;

typedef enum {
    QP_RESULT_OK,
    QP_RESULT_BUSY,
    QP_RESULT_INVALID,
    QP_RESULT_DENIED,
    QP_RESULT_UNAVAILABLE,
    QP_RESULT_IO,
    QP_RESULT_TIMEOUT,
    QP_RESULT_CANCELED
} qp_result_t;

typedef struct {
    inspection_frame_t frame;
    qp_lease_id_t lease_id;
} qp_frame_view_t;

typedef enum {
    QP_CMD_STATUS,
    QP_CMD_MARKER_SET,
    QP_CMD_TUNE_GET,
    QP_CMD_TUNE_SET,
    QP_CMD_TUNE_SAVE,
    QP_CMD_GATE,
    QP_CMD_LIGHT,
    QP_CMD_SNAP,
    QP_CMD_STATS,
    QP_CMD_STATS_RESET,
    QP_CMD_MEASURE_START,
    QP_CMD_MEASURE_STOP
} qp_command_t;

typedef enum {
    QP_TUNE_ANGLES,
    QP_TUNE_BEAM,
    QP_TUNE_GATE_HOLD,
    QP_TUNE_MOTOR_SETTLE,
    QP_TUNE_MOTOR_RELEASE,
    QP_TUNE_LIGHT_SETTLE,
    QP_TUNE_JAM_TIMEOUT,
    QP_TUNE_BEAM_CONFIRM,
    QP_TUNE_JAM_RETRY
} qp_tune_field_t;

typedef struct {
    qp_tune_field_t field;
    union {
        struct { uint16_t pass, reject, neutral; } angles;
        struct {
            uint16_t block, clear;
            bool has_polarity, blocked_when_low;
        } beam;
        uint16_t value;
    } value;
} qp_tune_change_t;

typedef struct {
    inspection_state_t state;
    inspection_error_t error;
    uint16_t sensor_raw, allowed_markers;
    bool automatic, beam_calibrated, beam_known, beam_blocked;
    bool camera_ready, inference_ready, simulated, motor_running;
} qp_inspection_status_t;

typedef struct {
    QEvt super;
    qp_request_id_t request_id;
    qp_command_t command;
    union {
        uint16_t allowed_markers;
        uint16_t gate_angle;
        uint8_t light_percent;
        qp_tune_change_t tune;
        char scenario[3];
    } args;
} qp_command_request_evt_t;

typedef struct {
    QEvt super;
    qp_request_id_t request_id;
    qp_command_t command;
    qp_result_t result;
    storage_result_t storage_result;
    union {
        qp_inspection_status_t status;
        uint16_t allowed_markers;
        inspection_config_t tuning;
        inspection_metrics_t metrics;
        qp_frame_view_t snap;
    } data;
} qp_command_reply_evt_t;

typedef enum {
    QP_STORAGE_SORT,
    QP_STORAGE_REMOUNT,
    QP_STORAGE_LOAD_SETTINGS,
    QP_STORAGE_SAVE_SETTINGS
} qp_storage_op_t;

typedef struct {
    QEvt super;
    qp_request_id_t request_id;
    qp_storage_op_t operation;
    union {
        struct {
            inspection_record_t record;
            qp_frame_view_t defect;
        } sort;
        inspection_config_t settings;
    } data;
} qp_storage_request_evt_t;

typedef struct {
    QEvt super;
    qp_request_id_t request_id;
    qp_storage_op_t operation;
    storage_result_t result;
    qp_lease_id_t consumed_lease_id;
    inspection_config_t settings;
    uint32_t started_ms, started_cycles, elapsed_ms, elapsed_cycles;
} qp_storage_reply_evt_t;

typedef struct {
    QEvt super;
    storage_result_t result;
} qp_storage_health_evt_t;

typedef enum { QP_CAMERA_CAPTURE, QP_CAMERA_INFER, QP_CAMERA_RELEASE, QP_CAMERA_RECOVER } qp_camera_op_t;

typedef struct {
    QEvt super;
    qp_request_id_t request_id;
    qp_camera_op_t operation;
    qp_lease_id_t lease_id;
} qp_camera_request_evt_t;

typedef struct {
    QEvt super;
    qp_request_id_t request_id;
    qp_camera_op_t operation;
    qp_result_t result;
    qp_lease_id_t lease_id;
    bool uniform;
    union {
        qp_frame_view_t capture;
        inspection_prediction_t prediction;
    } data;
} qp_camera_reply_evt_t;

typedef struct {
    QEvt super;
    qp_request_id_t request_id;
} qp_cancel_evt_t;

typedef struct {
    QEvt super;
    qp_request_id_t request_id;
    qp_lease_id_t lease_id;
    qp_result_t result;
} qp_frame_consumed_evt_t;

typedef struct {
    QEvt super;
    app_adc_sample_t sample;
} qp_adc_sample_evt_t;

typedef enum { QP_MOTOR_DISABLE, QP_MOTOR_ENABLE, QP_MOTOR_ACK_STOP } qp_motor_action_t;

typedef struct {
    QEvt super;
    qp_request_id_t request_id;
    qp_motor_action_t action;
    uint32_t arm_generation;
} qp_motor_request_evt_t;

typedef struct {
    QEvt super;
    qp_request_id_t request_id;
    uint32_t changed_ms, changed_cycles;
    uint32_t arm_generation;
    bool running, stop_latched;
} qp_motor_state_evt_t;

#endif
