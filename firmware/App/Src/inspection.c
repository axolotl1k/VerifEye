#include "inspection.h"

#include <string.h>

#define ADC_MAX 4095U
#define JAM_RETRY_WINDOW_MS 500U
#define JAM_RETRY_PAUSE_MS 100U
#define JAM_RETRY_MIN_RUN_MS 100U

static void enter(inspection_t *s, inspection_state_t state, uint32_t now)
{
    s->state = state;
    s->entered_ms = now;
    if (s->services->state_changed != NULL)
    {
        s->services->state_changed(state, now, s->services->simulation);
    }
}

static bool light_off(inspection_t *s, uint32_t now)
{
    if (!s->light_on) { return true; }
    if (!s->io->light(s->ambient, false, now)) { return false; }
    s->light_on = false;
    return true;
}

static void set_motor(inspection_t *s, bool enabled)
{
    if (s->motor_running == enabled) { return; }
    s->io->motor(enabled);
    s->motor_running = enabled;
}

static void fault(inspection_t *s, inspection_error_t error, uint32_t now)
{
    if (s->state == INS_FAULT) { return; }
    set_motor(s, false);
    s->error = error;
    s->error_pending = true;
    s->gate_watch = false;
    s->beam_candidate_pending = false;
    s->io->indicate(INS_LED_FAULT);
    (void)light_off(s, now);
    enter(s, INS_FAULT, now);
}

static bool release_frame(inspection_t *s)
{
    if (!s->held) { return true; }
    if (s->services->frame_release(s->frame.sequence) != INS_OK) { return false; }
    s->held = false;
    return true;
}

static inspection_result_t poll_store(inspection_t *s)
{
    const inspection_result_t result = s->io->store_poll();
    s->store_pending = result == INS_BUSY;
    return result;
}

static inspection_result_t store_record(inspection_t *s, const inspection_record_t *record,
                                        const inspection_frame_t *frame)
{
    if (!s->store_pending)
    {
        const inspection_result_t result = s->io->store(record, frame);
        if (result != INS_OK || s->io->store_poll == NULL) { return result; }
    }
    return poll_store(s);
}

static void update_beam(inspection_t *s, uint16_t raw)
{
    s->sensor_raw = raw;
    if (!s->config.sensor_calibrated) { return; }
    const inspection_beam_t beam = inspection_classify_beam(&s->config, raw);
    if (beam == INS_BEAM_BLOCKED)
    {
        s->blocked = true;
        s->beam_known = true;
    }
    else if (beam == INS_BEAM_CLEAR)
    {
        s->blocked = false;
        s->beam_known = true;
        s->ambient = raw;
    }
    if (s->beam_known && !s->blocked)
    {
        if (!inspection_active(s)) { s->armed = true; }
        if (!s->automatic) { s->gate_watch = false; }
    }
}

bool inspection_frame_valid(const inspection_frame_t *frame, bool synthetic)
{
    return frame->pixels != NULL && frame->width != 0U && frame->height != 0U &&
           frame->stride >= 2U * frame->width && frame->bytes <= 153600U &&
           frame->bytes == (size_t)frame->height * frame->stride &&
           frame->format == INS_RGB565_LE && frame->synthetic == synthetic;
}

static bool frame_uniform(const inspection_frame_t *frame)
{
    const uint8_t low = frame->pixels[0];
    const uint8_t high = frame->pixels[1];
    const size_t row_bytes = 2U * frame->width;
    for (size_t y = 0; y < frame->height; ++y)
    {
        const uint8_t *row = frame->pixels + y * frame->stride;
        for (size_t x = 0; x < row_bytes; x += 2U)
        {
            if (row[x] != low || row[x + 1U] != high) { return false; }
        }
    }
    return true;
}

static void start(inspection_t *s, const inspection_input_t *in, uint32_t now)
{
    set_motor(s, false);
    uint32_t sequence = s->record.sequence + 1U;
    const uint32_t trigger_ms = s->automatic ? s->beam_candidate_ms : now;
    s->record = (inspection_record_t){.sequence = sequence, .trigger_ms = trigger_ms,
                                    .prediction.marker_class = UINT8_MAX};
    s->frame = (inspection_frame_t){0};
    s->armed = false;
    s->beam_candidate_pending = false;
    s->camera_retried = false;
    s->jam_retried = false;
    if (!s->services->camera_available) { fault(s, INS_ERR_CAMERA_UNAVAILABLE, now); }
    else if (!s->services->inference_available) { fault(s, INS_ERR_INFERENCE_UNAVAILABLE, now); }
    else if (!in->storage_ready) { fault(s, INS_ERR_STORAGE, now); }
    else if (s->config.allowed_markers == 0U) { fault(s, INS_ERR_POLICY, now); }
    else
    {
        s->light_on = true;
        if (!s->io->light(s->ambient, true, now)) { fault(s, INS_ERR_LIGHT, now); return; }
        s->io->indicate(INS_LED_BUSY);
        enter(s, INS_LIGHT_PREPARE, now);
    }
}

static void process_fault(inspection_t *s, const inspection_input_t *in, uint32_t now)
{
    if (s->request_pending)
    {
        inspection_result_t r = s->services->frame_get(&s->frame);
        if (r == INS_OK) { s->held = true; }
        if (r != INS_BUSY && r != INS_NOT_READY) { s->request_pending = false; }
    }
    if (s->recovery_pending)
    {
        const inspection_result_t r = s->services->recover_camera();
        s->recovery_pending = r == INS_BUSY || r == INS_NOT_READY;
    }
    if (s->store_pending && s->held) { (void)poll_store(s); }
    if (!s->store_pending) { (void)release_frame(s); }
    bool lights_safe = light_off(s, now);
    if (s->error_pending && !s->held && !s->request_pending &&
        (s->store_pending || (!in->console_busy && in->storage_ready)))
    {
        inspection_record_t event = s->record;
        event.outcome = INS_ERROR;
        event.error = s->error;
        event.completed_ms = s->entered_ms;
        inspection_result_t r = store_record(s, &event, NULL);
        if (r != INS_BUSY) { s->error_pending = false; }
    }
    if (in->acknowledge && !in->stop && !in->beam_sample_paused &&
        in->sensor_ok && in->storage_ready && lights_safe &&
        (!s->config.sensor_calibrated || (s->beam_known && !s->blocked)) &&
        !s->held && !s->request_pending && !s->recovery_pending && !s->store_pending && !s->error_pending)
    {
        if (s->gate_displaced && !s->io->gate(s->config.neutral_angle)) { return; }
        s->gate_displaced = false;
        s->error = INS_ERR_NONE;
        s->io->indicate(INS_LED_IDLE);
        enter(s, INS_IDLE, now);
    }
}

static void process_capture(inspection_t *s, uint32_t now)
{
    inspection_result_t r = s->services->frame_get(&s->frame);
    const uint32_t elapsed = now - s->entered_ms;
    if (r == INS_OK)
    {
        s->request_pending = false;
        s->held = true;
        if (elapsed > s->config.capture_timeout_ms) { fault(s, INS_ERR_CAPTURE_TIMEOUT, now); }
        else if (!inspection_frame_valid(&s->frame, s->services->simulation)) { fault(s, INS_ERR_CAMERA, now); }
        else if (frame_uniform(&s->frame))
        {
            if (s->camera_retried || s->services->recover_camera == NULL) { fault(s, INS_ERR_CAMERA, now); }
            else { enter(s, INS_CAMERA_RECOVER, now); }
        }
        else if (!light_off(s, now)) { fault(s, INS_ERR_LIGHT, now); }
        else { enter(s, INS_INFER, now); }
    }
    else if (r != INS_BUSY && r != INS_NOT_READY)
    {
        s->request_pending = false;
        fault(s, r == INS_TIMEOUT ? INS_ERR_CAPTURE_TIMEOUT : INS_ERR_CAMERA, now);
    }
    else if (elapsed >= s->config.capture_timeout_ms)
    {
        fault(s, INS_ERR_CAPTURE_TIMEOUT, now);
    }
}

static void recover_camera(inspection_t *s, uint32_t now)
{
    if (!release_frame(s)) { fault(s, INS_ERR_RELEASE, now); return; }
    s->camera_retried = true;
    const inspection_result_t result = s->services->recover_camera();
    s->recovery_pending = result == INS_BUSY || result == INS_NOT_READY;
    if (s->recovery_pending) { return; }
    const uint32_t finished = s->io->now_ms == NULL ? now : s->io->now_ms();
    if (result != INS_OK) { fault(s, INS_ERR_CAMERA, finished); }
    else { enter(s, INS_LIGHT_PREPARE, finished); }
}

static void process_inference(inspection_t *s, uint32_t now)
{
    inspection_prediction_t *p = &s->record.prediction;
    inspection_result_t r = s->services->infer(&s->frame, p);
    if (r == INS_BUSY) { return; }
    if (r != INS_OK || !inspection_prediction_valid(&s->config, &s->frame, p, s->services->simulation))
    {
        fault(s, r == INS_UNAVAILABLE ? INS_ERR_INFERENCE_UNAVAILABLE : INS_ERR_INFERENCE, now);
        return;
    }
    if (s->services->inference_finished != NULL)
    {
        s->services->inference_finished(now, p->duration_us, s->services->simulation);
    }
    s->record.outcome = inspection_classify_prediction(&s->config, p);
    enter(s, INS_SORT, now);
}

inspection_config_t inspection_defaults(bool synthetic, bool live_camera)
{
    return (inspection_config_t){
        .block_threshold = 3000U, .clear_threshold = 2200U,
        .allowed_markers = synthetic ? 1U : 0U,
        .pass_angle = INS_GATE_OFF_DEG, .reject_angle = INS_GATE_ON_DEG, .neutral_angle = INS_GATE_OFF_DEG,
        .score_scale = 1000U, .settle_ms = 100U, .gate_hold_ms = 300U,
        .motor_settle_ms = 100U, .motor_release_ms = 300U, .jam_timeout_ms = 2500U,
        .jam_retry_enabled = true, .beam_confirm_ms = 40U,
        .capture_timeout_ms = live_camera ? 250U : 100U, .storage_timeout_ms = 500U,
    };
}

inspection_beam_t inspection_classify_beam(const inspection_config_t *config, uint16_t raw)
{
    if (config->blocked_when_low ? raw <= config->block_threshold : raw >= config->block_threshold) {
        return INS_BEAM_BLOCKED;
    }
    if (config->blocked_when_low ? raw >= config->clear_threshold : raw <= config->clear_threshold) {
        return INS_BEAM_CLEAR;
    }
    return INS_BEAM_UNCHANGED;
}

bool inspection_prediction_valid(const inspection_config_t *config, const inspection_frame_t *frame,
                                 const inspection_prediction_t *prediction, bool synthetic)
{
    return prediction->model_used != synthetic && prediction->frame_sequence == frame->sequence &&
           prediction->score_scale == config->score_scale &&
           (prediction->valid ? prediction->marker_class < 16U : prediction->marker_class == UINT8_MAX);
}

inspection_outcome_t inspection_classify_prediction(const inspection_config_t *config,
                                                    const inspection_prediction_t *prediction)
{
    const bool allowed = prediction->valid && prediction->marker_class < 16U &&
                         prediction->peak_score >= config->min_peak_score &&
                         (config->allowed_markers & (1U << prediction->marker_class)) != 0U;
    return allowed ? INS_PASS : INS_REJECT;
}

bool inspection_motion_config_valid(const inspection_config_t *config)
{
    return config->settle_ms <= 1000U && config->motor_settle_ms <= 1000U &&
           config->beam_confirm_ms <= 1000U &&
           config->gate_hold_ms < config->jam_timeout_ms &&
           config->motor_release_ms < config->jam_timeout_ms - config->gate_hold_ms &&
           config->pass_angle >= 20U && config->pass_angle <= 135U &&
           config->reject_angle >= 20U && config->reject_angle <= 135U &&
           config->neutral_angle >= 20U && config->neutral_angle <= 135U &&
           config->pass_angle != config->reject_angle;
}

bool inspection_beam_config_valid(const inspection_config_t *config)
{
    return config->block_threshold <= ADC_MAX && config->clear_threshold <= ADC_MAX &&
           (config->blocked_when_low ? config->block_threshold < config->clear_threshold :
                                       config->block_threshold > config->clear_threshold);
}

bool inspection_init(inspection_t *s, const inspection_config_t *config,
                     const inspection_services_t *services, const inspection_io_t *io)
{
    if (s == NULL || config == NULL || services == NULL || io == NULL ||
        io->light == NULL || io->gate == NULL || io->motor == NULL ||
        io->store == NULL || io->indicate == NULL ||
        (services->camera_available && (services->camera_process == NULL ||
         services->capture_request == NULL || services->frame_get == NULL || services->frame_release == NULL)) ||
        (services->inference_available && services->infer == NULL) ||
        config->score_scale == 0U || config->capture_timeout_ms == 0U || config->capture_timeout_ms > 1000U ||
        config->storage_timeout_ms == 0U || config->storage_timeout_ms > 60000U ||
        !inspection_motion_config_valid(config) ||
        (config->sensor_calibrated && !inspection_beam_config_valid(config)))
    {
        return false;
    }

    memset(s, 0, sizeof(*s));
    s->config = *config;
    s->services = services;
    s->io = io;
    s->io->motor(false);
    s->io->indicate(INS_LED_IDLE);
    return true;
}

static void record_metrics(inspection_t *s)
{
    if (s->services->simulation || s->io->now_ms == NULL) { return; }

    const inspection_prediction_t *prediction = &s->record.prediction;
    s->metrics = (inspection_metrics_t){
        .sequence = s->record.sequence,
        .capture_us = s->frame.capture_us,
        .vsync_dma_us = s->frame.vsync_dma_us,
        .camera_timing_valid = s->frame.camera_timing_valid,
        .preprocess_us = prediction->preprocess_us,
        .inference_us = prediction->invoke_us,
        .cycle_ms = s->io->now_ms() - s->record.trigger_ms,
        .available = true,
        .inference_timed = prediction->duration_us != 0U,
    };
}

static bool finish_log(inspection_t *s, uint32_t now)
{
    if (!release_frame(s))
    {
        fault(s, INS_ERR_RELEASE, now);
        return false;
    }
    ++s->completed;
    record_metrics(s);
    return true;
}

void inspection_process(inspection_t *s, const inspection_input_t *in, uint32_t now)
{
    if (in->stop) { fault(s, INS_ERR_STOP, now); }
    if (s->services->camera_process != NULL) { s->services->camera_process(); }
    if (!in->sensor_ok)
    {
        s->beam_known = false;
        s->armed = false;
    }
    else if (!in->beam_sample_paused) { update_beam(s, in->sensor_raw); }

    if (!in->sensor_ok) { fault(s, INS_ERR_SENSOR, now); }
    else if (!in->beam_sample_paused && s->gate_watch && s->blocked &&
             (uint32_t)(now - s->gate_ms) > s->config.jam_timeout_ms)
    {
        fault(s, INS_ERR_CONVEYOR_JAM, now);
    }
    if (!in->storage_ready && inspection_active(s)) { fault(s, INS_ERR_STORAGE, now); }
    if (s->state == INS_FAULT) { process_fault(s, in, now); return; }

    switch (s->state)
    {
    case INS_IDLE:
    {
        if (in->toggle_mode) { s->automatic = !s->automatic; }
        const bool ready = !in->console_busy && !in->beam_sample_paused;
        const bool candidate = s->automatic && ready && s->beam_known && s->blocked && s->armed;
        if (candidate && !s->beam_candidate_pending) { s->beam_candidate_ms = now; }
        s->beam_candidate_pending = candidate;
        const bool confirmed = candidate && (uint32_t)(now - s->beam_candidate_ms) >= s->config.beam_confirm_ms;
        if (ready && (s->automatic ? confirmed : in->trigger))
        {
            start(s, in, now);
        }
        else
        {
            set_motor(s, s->automatic && s->beam_known && (!s->blocked || candidate) &&
                         ready && in->storage_ready &&
                         s->config.allowed_markers != 0U &&
                         s->services->camera_available && s->services->inference_available);
        }
        break;
    }
    case INS_LIGHT_PREPARE:
    {
        if (!s->automatic && in->beam_sample_paused) { break; }
        const uint32_t settle_ms = s->automatic && s->config.motor_settle_ms > s->config.settle_ms
                                       ? s->config.motor_settle_ms : s->config.settle_ms;
        if ((uint32_t)(now - s->entered_ms) >= settle_ms)
        {
            if (!s->beam_known)
            {
                fault(s, INS_ERR_SENSOR_UNCALIBRATED, now);
                break;
            }
            inspection_result_t r = s->services->capture_request();
            if (r == INS_OK)
            {
                s->request_pending = true;
                enter(s, INS_CAPTURE_WAIT, now);
            }
            else if (r != INS_BUSY) { fault(s, INS_ERR_CAMERA, now); }
            else if ((uint32_t)(now - s->entered_ms) >= settle_ms + s->config.capture_timeout_ms)
            {
                fault(s, INS_ERR_CAPTURE_TIMEOUT, now);
            }
        }
        break;
    }
    case INS_CAPTURE_WAIT:
        process_capture(s, now);
        break;
    case INS_CAMERA_RECOVER:
        recover_camera(s, now);
        break;
    case INS_INFER:
        process_inference(s, now);
        break;
    case INS_SORT:
        if (!s->io->gate(s->record.outcome == INS_PASS ? s->config.pass_angle : s->config.reject_angle))
        {
            fault(s, INS_ERR_SERVO, now);
        }
        else
        {
            s->gate_displaced = true;
            s->gate_watch = s->automatic || s->blocked;
            s->gate_ms = now;
            s->record.completed_ms = now;
            s->io->indicate(s->record.outcome == INS_PASS ? INS_LED_PASS : INS_LED_REJECT);
            enter(s, INS_LOG, now);
        }
        break;
    case INS_LOG:
    {
        const inspection_result_t r = store_record(s, &s->record, &s->frame);
        if (r == INS_OK)
        {
            if (finish_log(s, now)) { enter(s, INS_WAIT_CLEAR, now); }
        }
        else if (s->store_pending)
        {
            enter(s, INS_WAIT_CLEAR, now);
        }
        else if (r != INS_BUSY || (uint32_t)(now - s->entered_ms) >= s->config.storage_timeout_ms)
        {
            fault(s, INS_ERR_STORAGE, now);
        }
        break;
    }
    case INS_WAIT_CLEAR:
    {
        if (s->store_pending)
        {
            const inspection_result_t r = poll_store(s);
            if (r == INS_OK && !finish_log(s, now)) { break; }
            if (r != INS_OK && r != INS_BUSY) { fault(s, INS_ERR_STORAGE, now); break; }
        }
        if (s->gate_displaced)
        {
            const uint32_t elapsed = now - s->gate_ms;
            if (in->beam_sample_paused || !s->beam_known || elapsed < s->config.gate_hold_ms) { break; }
            const uint32_t remaining = elapsed < s->config.jam_timeout_ms ? s->config.jam_timeout_ms - elapsed : 0U;
            if (s->automatic && s->motor_running && s->blocked && s->config.jam_retry_enabled && !s->jam_retried &&
                (uint32_t)(now - s->motor_resumed_ms) >= s->config.motor_release_ms &&
                remaining <= JAM_RETRY_WINDOW_MS && remaining >= JAM_RETRY_PAUSE_MS + JAM_RETRY_MIN_RUN_MS)
            {
                set_motor(s, false);
                s->jam_retried = true;
                s->jam_retry_started_ms = now;
                break;
            }
            if (s->automatic && !s->motor_running)
            {
                if (s->jam_retried && ((uint32_t)(now - s->jam_retry_started_ms) < JAM_RETRY_PAUSE_MS ||
                                      (s->blocked && remaining < JAM_RETRY_MIN_RUN_MS))) { break; }
                set_motor(s, true);
                s->motor_resumed_ms = now;
            }
            if (s->blocked || (s->automatic &&
                (uint32_t)(now - s->motor_resumed_ms) < s->config.motor_release_ms)) { break; }
            if (!s->io->gate(s->config.neutral_angle)) { fault(s, INS_ERR_SERVO, now); break; }
            s->gate_displaced = false;
            s->gate_watch = false;
        }
        if (s->store_pending) { set_motor(s, false); }
        else
        {
            s->armed = true;
            s->io->indicate(INS_LED_IDLE);
            enter(s, INS_IDLE, now);
        }
        break;
    }
    case INS_FAULT:
        break;
    }
}

bool inspection_active(const inspection_t *s)
{
    return s->state != INS_IDLE && s->state != INS_FAULT;
}

bool inspection_quiescent(const inspection_t *s)
{
    return !inspection_active(s) && !s->held && !s->request_pending && !s->recovery_pending && !s->store_pending;
}

const char *inspection_state_name(inspection_state_t state)
{
    static const char *const names[] = {
        "IDLE", "LIGHT_PREPARE", "CAPTURE_WAIT", "INFER", "SORT", "LOG", "WAIT_CLEAR", "FAULT",
        "CAMERA_RECOVER"
    };
    return (unsigned)state < sizeof(names) / sizeof(names[0]) ? names[state] : "UNKNOWN";
}

const char *inspection_error_name(inspection_error_t error)
{
    static const char *const names[] = {
        "NONE", "ERR_STOP", "ERR_SENSOR", "ERR_SENSOR_UNCALIBRATED", "ERR_LIGHT",
        "ERR_CAMERA_UNAVAILABLE", "ERR_CAMERA", "ERR_CAPTURE_TIMEOUT",
        "ERR_INFERENCE_UNAVAILABLE", "ERR_INFERENCE", "ERR_POLICY",
        "ERR_SERVO", "ERR_STORAGE", "ERR_RELEASE", "ERR_CONVEYOR_JAM"
    };
    return (unsigned)error < sizeof(names) / sizeof(names[0]) ? names[error] : "UNKNOWN";
}
