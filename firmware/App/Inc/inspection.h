#ifndef APP_INSPECTION_H
#define APP_INSPECTION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    INS_OK, INS_BUSY, INS_NOT_READY, INS_UNAVAILABLE, INS_IO, INS_TIMEOUT
} inspection_result_t;

typedef enum {
    INS_IDLE, INS_LIGHT_PREPARE, INS_CAPTURE_WAIT, INS_INFER,
    INS_SORT, INS_LOG, INS_WAIT_CLEAR, INS_FAULT, INS_CAMERA_RECOVER
} inspection_state_t;

typedef enum {
    INS_ERR_NONE, INS_ERR_STOP, INS_ERR_SENSOR, INS_ERR_SENSOR_UNCALIBRATED,
    INS_ERR_LIGHT, INS_ERR_CAMERA_UNAVAILABLE, INS_ERR_CAMERA, INS_ERR_CAPTURE_TIMEOUT,
    INS_ERR_INFERENCE_UNAVAILABLE, INS_ERR_INFERENCE, INS_ERR_POLICY,
    INS_ERR_SERVO, INS_ERR_STORAGE, INS_ERR_RELEASE, INS_ERR_CONVEYOR_JAM
} inspection_error_t;

typedef enum { INS_LED_IDLE, INS_LED_BUSY, INS_LED_PASS, INS_LED_REJECT, INS_LED_FAULT } inspection_led_t;
typedef enum { INS_PASS, INS_REJECT, INS_ERROR } inspection_outcome_t;
enum { INS_GATE_ON_DEG = 20U, INS_GATE_OFF_DEG = 80U };
typedef enum { INS_RGB565_LE, INS_PIXEL_UNSUPPORTED } inspection_pixel_format_t;

typedef struct {
    const uint8_t *pixels;
    size_t bytes;
    uint32_t sequence, captured_ms, capture_us, vsync_dma_us;
    uint16_t width, height, stride;
    inspection_pixel_format_t format;
    bool synthetic, camera_timing_valid;
} inspection_frame_t;

typedef struct {
    uint32_t frame_sequence, duration_us, preprocess_us, invoke_us, score_scale;
    int32_t peak_score;
    uint8_t marker_class;
    bool valid, model_used;
} inspection_prediction_t;

typedef struct {
    bool camera_available, inference_available, simulation;
    void (*camera_process)(void);
    inspection_result_t (*capture_request)(void);
    inspection_result_t (*frame_get)(inspection_frame_t *);
    inspection_result_t (*frame_release)(uint32_t sequence);
    inspection_result_t (*recover_camera)(void);
    inspection_result_t (*infer)(const inspection_frame_t *, inspection_prediction_t *);
    void (*state_changed)(inspection_state_t stage, uint32_t now_ms, bool synthetic);
    void (*inference_finished)(uint32_t now_ms, uint32_t duration_us, bool synthetic);
} inspection_services_t;

typedef struct {
    uint32_t sequence, trigger_ms, completed_ms;
    inspection_prediction_t prediction;
    inspection_outcome_t outcome;
    inspection_error_t error;
} inspection_record_t;

typedef struct {
    bool (*light)(uint16_t ambient_raw, bool enabled, uint32_t now_ms);
    bool (*gate)(uint16_t angle);
    void (*motor)(bool enabled);
    inspection_result_t (*store)(const inspection_record_t *, const inspection_frame_t *);
    /* When present, store queues a record and store_poll reports its completion. */
    inspection_result_t (*store_poll)(void);
    void (*indicate)(inspection_led_t);
    uint32_t (*now_ms)(void);
} inspection_io_t;

typedef struct {
    uint32_t sequence, capture_us, vsync_dma_us, preprocess_us, inference_us, cycle_ms;
    bool available, camera_timing_valid, inference_timed;
} inspection_metrics_t;

typedef struct {
    bool sensor_calibrated, blocked_when_low, jam_retry_enabled;
    uint16_t block_threshold, clear_threshold, allowed_markers;
    uint16_t pass_angle, reject_angle, neutral_angle;
    int32_t min_peak_score;
    uint32_t score_scale, settle_ms, capture_timeout_ms, storage_timeout_ms, gate_hold_ms;
    uint32_t motor_settle_ms, motor_release_ms, jam_timeout_ms, beam_confirm_ms;
} inspection_config_t;

typedef struct {
    bool sensor_ok, storage_ready, console_busy, beam_sample_paused;
    bool trigger, toggle_mode, stop, acknowledge;
    uint16_t sensor_raw;
} inspection_input_t;

typedef struct {
    inspection_config_t config;
    const inspection_services_t *services;
    const inspection_io_t *io;
    inspection_state_t state;
    inspection_error_t error;
    inspection_record_t record;
    inspection_frame_t frame;
    inspection_metrics_t metrics;
    uint32_t entered_ms, gate_ms, motor_resumed_ms, completed;
    uint32_t beam_candidate_ms, jam_retry_started_ms;
    uint16_t ambient, sensor_raw;
    bool automatic, beam_known, blocked, armed, request_pending, held;
    bool light_on, gate_watch, gate_displaced, error_pending, motor_running, camera_retried;
    bool beam_candidate_pending, jam_retried, recovery_pending, store_pending;
} inspection_t;

typedef enum { INS_BEAM_UNCHANGED, INS_BEAM_CLEAR, INS_BEAM_BLOCKED } inspection_beam_t;

inspection_config_t inspection_defaults(bool synthetic, bool live_camera);
inspection_beam_t inspection_classify_beam(const inspection_config_t *, uint16_t raw);
bool inspection_prediction_valid(const inspection_config_t *, const inspection_frame_t *,
                                 const inspection_prediction_t *, bool synthetic);
inspection_outcome_t inspection_classify_prediction(const inspection_config_t *,
                                                    const inspection_prediction_t *);
bool inspection_motion_config_valid(const inspection_config_t *);
bool inspection_beam_config_valid(const inspection_config_t *);
bool inspection_init(inspection_t *, const inspection_config_t *,
                     const inspection_services_t *, const inspection_io_t *);
void inspection_process(inspection_t *, const inspection_input_t *, uint32_t now_ms);
bool inspection_active(const inspection_t *);
bool inspection_quiescent(const inspection_t *);
bool inspection_frame_valid(const inspection_frame_t *frame, bool synthetic);
const char *inspection_state_name(inspection_state_t);
const char *inspection_error_name(inspection_error_t);

extern const inspection_services_t inspection_services;
#if INFERENCE_LIVE
const inspection_services_t *inspection_live_services_init(bool camera_ready, bool inference_ready);
#endif

#ifdef INSPECTION_SIMULATION
void inspection_simulate_pass(bool pass);
#endif

#endif
