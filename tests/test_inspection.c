#include "inspection.h"
#include "unity.h"

static inspection_t fsm;
static inspection_config_t config;
static inspection_services_t services;
static inspection_input_t input;
static inspection_result_t request_result, get_result, release_result, infer_result, store_result;
static inspection_result_t recovery_result;
static inspection_result_t store_completion;
static inspection_prediction_t prediction;
static inspection_frame_t next_frame;
static unsigned state_changes;
static inspection_record_t latest;
static inspection_led_t led;
static unsigned gates, requests, releases, stores, measures, advances;
static unsigned recoveries;
static uint16_t angle;
static bool borrowed, pending, illuminated, gate_ok, light_ok;
static bool motor_enabled;
static const uint8_t pixels[8] = {0x20U, 0U, 0x21U, 0U, 0x20U, 0U, 0x20U, 0U};
static const uint8_t uniform_pixels[8] = {0x20U, 0U, 0x20U, 0U, 0x20U, 0U, 0x20U, 0U};

static bool light(uint16_t ambient, bool on, uint32_t now_ms)
{
    (void)ambient;
    (void)now_ms;
    illuminated = on;
    return light_ok;
}
static bool gate(uint16_t target)
{
    angle = target;
    ++gates;
    return gate_ok;
}
static void indicate(inspection_led_t value) { led = value; }
static void motor(bool enabled) { motor_enabled = enabled; }
static void advance(void) { ++advances; }

static inspection_result_t request(void)
{
    TEST_ASSERT_FALSE(motor_enabled);
    TEST_ASSERT_FALSE(borrowed);
    TEST_ASSERT_FALSE(pending);
    ++requests;
    if (request_result == INS_OK) { pending = true; }
    return request_result;
}
static inspection_result_t get(inspection_frame_t *frame)
{
    TEST_ASSERT_TRUE(pending);
    if (get_result == INS_OK)
    {
        *frame = next_frame;
        borrowed = true;
    }
    if (get_result != INS_BUSY && get_result != INS_NOT_READY) { pending = false; }
    return get_result;
}
static inspection_result_t release(uint32_t sequence)
{
    TEST_ASSERT_TRUE(borrowed);
    TEST_ASSERT_EQUAL_UINT32(73U, sequence);
    ++releases;
    if (release_result == INS_OK) { borrowed = false; }
    return release_result;
}
static inspection_result_t recover_camera(void)
{
    TEST_ASSERT_FALSE(borrowed);
    TEST_ASSERT_FALSE(motor_enabled);
    if (recoveries == 0U) { TEST_ASSERT_TRUE(illuminated); }
    ++recoveries;
    return recovery_result;
}

static inspection_result_t infer(const inspection_frame_t *frame, inspection_prediction_t *out)
{
    TEST_ASSERT_TRUE(borrowed);
    TEST_ASSERT_EQUAL_UINT32(73U, frame->sequence);
    *out = prediction;
    return infer_result;
}
static inspection_result_t store(const inspection_record_t *record, const inspection_frame_t *frame)
{
    if (record->outcome == INS_ERROR) { TEST_ASSERT_NULL(frame); }
    else
    {
        TEST_ASSERT_NOT_NULL(frame);
        TEST_ASSERT_TRUE(borrowed);
        TEST_ASSERT_EQUAL_UINT32(73U, frame->sequence);
    }
    latest = *record;
    ++stores;
    return store_result;
}
static void measure(uint32_t now, uint32_t duration, bool synthetic)
{
    (void)now;
    TEST_ASSERT_TRUE(synthetic);
    TEST_ASSERT_EQUAL_UINT32(prediction.duration_us, duration);
    ++measures;
}

static void state_changed(inspection_state_t state, uint32_t now, bool synthetic)
{
    (void)now;
    TEST_ASSERT_TRUE(synthetic);
    TEST_ASSERT_EQUAL(state, fsm.state);
    ++state_changes;
}

static const inspection_io_t io = {
    .light = light, .gate = gate, .motor = motor, .store = store, .indicate = indicate,
};

static inspection_result_t poll_store(void) { return store_completion; }

void setUp(void)
{
    config = (inspection_config_t){
        .sensor_calibrated = true, .blocked_when_low = true,
        .block_threshold = 1000U, .clear_threshold = 1500U,
        .allowed_markers = 1U << 4U, .pass_angle = 135U, .reject_angle = 45U, .neutral_angle = 90U,
        .min_peak_score = 650, .score_scale = 1000U, .settle_ms = 10U,
        .capture_timeout_ms = 100U, .storage_timeout_ms = 20U,
        .jam_timeout_ms = 2500U,
    };
    services = (inspection_services_t){
        .camera_available = true, .inference_available = true, .simulation = true,
        .camera_process = advance, .capture_request = request, .frame_get = get,
        .frame_release = release, .recover_camera = recover_camera, .infer = infer,
        .inference_finished = measure,
        .state_changed = state_changed,
    };
    input = (inspection_input_t){.sensor_ok = true, .storage_ready = true, .sensor_raw = 2000U};
    prediction = (inspection_prediction_t){
        .valid = true, .frame_sequence = 73U, .peak_score = 800, .score_scale = 1000U,
        .marker_class = 4U, .duration_us = 123U, .model_used = false,
    };
    next_frame = (inspection_frame_t){
        .pixels = pixels, .bytes = sizeof(pixels), .sequence = 73U, .captured_ms = 11U,
        .width = 2U, .height = 2U, .stride = 4U, .format = INS_RGB565_LE, .synthetic = true,
    };
    latest = (inspection_record_t){0};
    state_changes = 0U;
    request_result = get_result = release_result = infer_result = store_result = INS_OK;
    recovery_result = INS_OK;
    recoveries = 0U;
    gates = requests = releases = stores = measures = advances = 0U;
    angle = 0U;
    borrowed = pending = illuminated = false;
    gate_ok = light_ok = true;
    TEST_ASSERT_TRUE(inspection_init(&fsm, &config, &services, &io));
}

void tearDown(void) {}

static void tick(uint32_t now)
{
    inspection_process(&fsm, &input, now);
    input.trigger = input.acknowledge = input.toggle_mode = false;
}
static void manual_begin(void)
{
    input.trigger = true;
    tick(0U);
}
static void to_log(void)
{
    manual_begin();
    tick(10U);
    tick(11U);
    tick(12U);
    tick(13U);
    TEST_ASSERT_EQUAL(INS_LOG, fsm.state);
}

static uint32_t completed_clock(void) { return 1234U; }

static void metrics_publish_only_after_the_record_is_saved(void)
{
    inspection_io_t timed_io = io;
    timed_io.now_ms = completed_clock;
    services.simulation = false;
    services.state_changed = NULL;
    services.inference_finished = NULL;
    next_frame.synthetic = false;
    next_frame.capture_us = 156000U;
    prediction.model_used = true;
    prediction.duration_us = 898000U;
    prediction.preprocess_us = 29000U;
    prediction.invoke_us = 869000U;
    TEST_ASSERT_TRUE(inspection_init(&fsm, &config, &services, &timed_io));

    to_log();
    TEST_ASSERT_FALSE(fsm.metrics.available);
    store_result = INS_BUSY;
    tick(14U);
    TEST_ASSERT_FALSE(fsm.metrics.available);

    store_result = INS_OK;
    tick(15U);
    TEST_ASSERT_TRUE(fsm.metrics.available);
    TEST_ASSERT_TRUE(fsm.metrics.inference_timed);
    TEST_ASSERT_EQUAL_UINT32(1U, fsm.metrics.sequence);
    TEST_ASSERT_EQUAL_UINT32(156000U, fsm.metrics.capture_us);
    TEST_ASSERT_EQUAL_UINT32(29000U, fsm.metrics.preprocess_us);
    TEST_ASSERT_EQUAL_UINT32(869000U, fsm.metrics.inference_us);
    TEST_ASSERT_EQUAL_UINT32(1234U, fsm.metrics.cycle_ms);
}

static void manual_inspection_waits_for_beam_and_holds_the_gate(void)
{
    fsm.config.sensor_calibrated = false;
    fsm.config.gate_hold_ms = 300U;
    manual_begin();
    TEST_ASSERT_EQUAL(INS_LIGHT_PREPARE, fsm.state);
    TEST_ASSERT_TRUE(illuminated);
    tick(9U);
    TEST_ASSERT_EQUAL_UINT(0U, requests);

    fsm.config.sensor_calibrated = true;
    tick(10U);
    tick(11U);
    tick(12U);
    tick(13U);
    tick(14U);
    TEST_ASSERT_EQUAL(INS_WAIT_CLEAR, fsm.state);
    TEST_ASSERT_EQUAL_UINT16(135U, angle);
    TEST_ASSERT_EQUAL(INS_PASS, latest.outcome);

    tick(312U);
    TEST_ASSERT_EQUAL_UINT16(135U, angle);
    tick(313U);
    TEST_ASSERT_EQUAL(INS_IDLE, fsm.state);
    TEST_ASSERT_EQUAL_UINT16(90U, angle);
    TEST_ASSERT_EQUAL_UINT(1U, requests);
}

static void auto_hysteresis_and_delayed_pass(void)
{
    input.toggle_mode = true;
    tick(0U);
    input.sensor_raw = 1200U;
    tick(1U);
    TEST_ASSERT_EQUAL(INS_IDLE, fsm.state);
    input.sensor_raw = 800U;
    tick(2U);
    TEST_ASSERT_EQUAL(INS_LIGHT_PREPARE, fsm.state);
    TEST_ASSERT_TRUE(illuminated);
    tick(11U);
    TEST_ASSERT_EQUAL_UINT(0U, requests);
    request_result = INS_BUSY;
    tick(12U);
    request_result = INS_OK;
    tick(13U);
    get_result = INS_NOT_READY;
    tick(14U);
    get_result = INS_BUSY;
    tick(15U);
    get_result = INS_OK;
    tick(16U);
    TEST_ASSERT_TRUE(borrowed);
    TEST_ASSERT_FALSE(illuminated);
    tick(17U);
    tick(18U);
    TEST_ASSERT_EQUAL_UINT16(135U, angle);
    store_result = INS_BUSY;
    tick(19U);
    TEST_ASSERT_TRUE(borrowed);
    store_result = INS_OK;
    tick(20U);
    TEST_ASSERT_FALSE(borrowed);
    TEST_ASSERT_EQUAL_UINT(1U, measures);
    TEST_ASSERT_EQUAL_UINT(1U, releases);
    TEST_ASSERT_EQUAL(INS_PASS, latest.outcome);
    TEST_ASSERT_EQUAL_UINT(2U, stores);
    TEST_ASSERT_FALSE(latest.prediction.model_used);
    tick(21U);
    TEST_ASSERT_EQUAL(INS_WAIT_CLEAR, fsm.state);
    input.sensor_raw = 1200U;
    tick(22U);
    TEST_ASSERT_EQUAL(INS_WAIT_CLEAR, fsm.state);
    input.sensor_raw = 1600U;
    tick(23U);
    TEST_ASSERT_EQUAL(INS_IDLE, fsm.state);
    TEST_ASSERT_EQUAL_UINT16(90U, angle);
    TEST_ASSERT_EQUAL_UINT(2U, requests);
    TEST_ASSERT_TRUE(advances > 0U);
    TEST_ASSERT_EQUAL_UINT(7U, state_changes);
}

static void reject_and_jam_recovery(void)
{
    prediction.marker_class = 7U;
    input.sensor_raw = 600U;
    to_log();
    TEST_ASSERT_EQUAL_UINT16(45U, angle);
    TEST_ASSERT_EQUAL(INS_LED_REJECT, led);
    tick(14U);
    TEST_ASSERT_EQUAL(INS_REJECT, latest.outcome);
    tick(2513U);
    TEST_ASSERT_EQUAL(INS_WAIT_CLEAR, fsm.state);
    tick(2514U);
    TEST_ASSERT_EQUAL(INS_ERR_CONVEYOR_JAM, fsm.error);
    TEST_ASSERT_EQUAL_STRING("ERR_CONVEYOR_JAM", inspection_error_name(latest.error));
    TEST_ASSERT_EQUAL(INS_LED_FAULT, led);
    input.acknowledge = true;
    tick(2515U);
    TEST_ASSERT_EQUAL_UINT(1U, gates);
    TEST_ASSERT_EQUAL(INS_FAULT, fsm.state);
    input.sensor_raw = 1600U;
    input.acknowledge = true;
    gate_ok = false;
    tick(2516U);
    TEST_ASSERT_EQUAL(INS_FAULT, fsm.state);
    gate_ok = true;
    input.acknowledge = true;
    tick(2517U);
    TEST_ASSERT_EQUAL(INS_IDLE, fsm.state);
    TEST_ASSERT_EQUAL_UINT16(90U, angle);
}

static void stop_drains_pending_capture_even_after_timeout(void)
{
    manual_begin();
    tick(10U);
    get_result = INS_NOT_READY;
    tick(110U);
    TEST_ASSERT_EQUAL(INS_ERR_CAPTURE_TIMEOUT, fsm.error);
    TEST_ASSERT_FALSE(inspection_quiescent(&fsm));
    input.stop = true;
    input.acknowledge = true;
    tick(111U);
    TEST_ASSERT_EQUAL(INS_FAULT, fsm.state);
    input.stop = false;
    get_result = INS_OK;
    release_result = INS_BUSY;
    tick(112U);
    TEST_ASSERT_TRUE(borrowed);
    TEST_ASSERT_FALSE(inspection_quiescent(&fsm));
    release_result = INS_OK;
    input.acknowledge = true;
    tick(113U);
    TEST_ASSERT_EQUAL(INS_IDLE, fsm.state);
    TEST_ASSERT_TRUE(inspection_quiescent(&fsm));
    TEST_ASSERT_EQUAL_UINT(2U, releases);
    TEST_ASSERT_EQUAL_UINT(0U, gates);
}

static void rejects_unknown_prediction_and_saves_frame(void)
{
    prediction.valid = false;
    prediction.marker_class = UINT8_MAX;
    prediction.peak_score = 245;
    manual_begin();
    tick(10U);
    tick(11U);
    tick(12U);
    TEST_ASSERT_EQUAL(INS_ERR_NONE, fsm.error);
    tick(13U);
    TEST_ASSERT_EQUAL_UINT16(45U, angle);
    tick(14U);
    TEST_ASSERT_FALSE(borrowed);
    TEST_ASSERT_EQUAL(INS_REJECT, latest.outcome);
    TEST_ASSERT_EQUAL_INT32(245, latest.prediction.peak_score);
    TEST_ASSERT_EQUAL_UINT(1U, gates);
}

static void storage_timeout_releases_and_blocks_sorting(void)
{
    to_log();
    store_result = INS_BUSY;
    tick(32U);
    TEST_ASSERT_EQUAL(INS_LOG, fsm.state);
    tick(33U);
    TEST_ASSERT_EQUAL(INS_ERR_STORAGE, fsm.error);
    store_result = INS_OK;
    tick(34U);
    TEST_ASSERT_FALSE(borrowed);
    TEST_ASSERT_EQUAL(INS_ERR_STORAGE, latest.error);
    TEST_ASSERT_EQUAL_UINT(1U, gates);
}

static void absent_services_and_policy_do_not_actuate(void)
{
    services.camera_available = false;
    manual_begin();
    TEST_ASSERT_EQUAL(INS_ERR_CAMERA_UNAVAILABLE, fsm.error);
    setUp();
    services.inference_available = false;
    manual_begin();
    TEST_ASSERT_EQUAL(INS_ERR_INFERENCE_UNAVAILABLE, fsm.error);
    setUp();
    fsm.config.sensor_calibrated = false;
    manual_begin();
    TEST_ASSERT_EQUAL(INS_LIGHT_PREPARE, fsm.state);
    tick(10U);
    TEST_ASSERT_EQUAL(INS_ERR_SENSOR_UNCALIBRATED, fsm.error);
    setUp();
    fsm.config.allowed_markers = 0U;
    input.console_busy = true;
    manual_begin();
    TEST_ASSERT_EQUAL(INS_IDLE, fsm.state);
    input.console_busy = false;
    manual_begin();
    TEST_ASSERT_EQUAL(INS_ERR_POLICY, fsm.error);
    TEST_ASSERT_EQUAL_UINT(0U, requests);
    TEST_ASSERT_EQUAL_UINT(0U, gates);
}

static void sensor_high_polarity_and_button_stop(void)
{
    config.blocked_when_low = false;
    config.block_threshold = 1600U;
    config.clear_threshold = 1000U;
    TEST_ASSERT_TRUE(inspection_init(&fsm, &config, &services, &io));
    input.sensor_raw = 800U;
    input.toggle_mode = true;
    tick(0U);
    input.sensor_raw = 1800U;
    tick(1U);
    TEST_ASSERT_EQUAL(INS_LIGHT_PREPARE, fsm.state);
    input.stop = true;
    tick(2U);
    TEST_ASSERT_EQUAL(INS_ERR_STOP, fsm.error);
    TEST_ASSERT_FALSE(illuminated);
    TEST_ASSERT_EQUAL_UINT(0U, gates);
}

static void camera_actuator_and_resource_failures(void)
{
    manual_begin();
    request_result = INS_BUSY;
    tick(10U);
    tick(110U);
    TEST_ASSERT_EQUAL(INS_ERR_CAPTURE_TIMEOUT, fsm.error);
    TEST_ASSERT_EQUAL_UINT(0U, gates);

    setUp();
    request_result = INS_IO;
    manual_begin();
    tick(10U);
    TEST_ASSERT_EQUAL(INS_ERR_CAMERA, fsm.error);

    setUp();
    manual_begin();
    tick(10U);
    get_result = INS_TIMEOUT;
    tick(11U);
    TEST_ASSERT_EQUAL(INS_ERR_CAPTURE_TIMEOUT, fsm.error);
    TEST_ASSERT_FALSE(borrowed);

    setUp();
    manual_begin();
    tick(10U);
    tick(111U);
    TEST_ASSERT_EQUAL(INS_ERR_CAPTURE_TIMEOUT, fsm.error);
    TEST_ASSERT_TRUE(borrowed);
    tick(112U);
    TEST_ASSERT_FALSE(borrowed);

    setUp();
    light_ok = false;
    manual_begin();
    TEST_ASSERT_EQUAL(INS_ERR_LIGHT, fsm.error);
    light_ok = true;
    input.acknowledge = true;
    tick(1U);
    TEST_ASSERT_EQUAL(INS_IDLE, fsm.state);

    setUp();
    manual_begin();
    tick(10U);
    tick(11U);
    tick(12U);
    gate_ok = false;
    tick(13U);
    TEST_ASSERT_EQUAL(INS_ERR_SERVO, fsm.error);
    tick(14U);
    TEST_ASSERT_FALSE(borrowed);

    setUp();
    input.storage_ready = false;
    manual_begin();
    TEST_ASSERT_EQUAL(INS_ERR_STORAGE, fsm.error);
    input.acknowledge = true;
    tick(1U);
    TEST_ASSERT_EQUAL(INS_FAULT, fsm.state);
    TEST_ASSERT_EQUAL_UINT(0U, stores);
    input.storage_ready = true;
    input.acknowledge = true;
    tick(2U);
    TEST_ASSERT_EQUAL(INS_IDLE, fsm.state);
}

static void rejects_invalid_configuration(void)
{
    config.allowed_markers = 0U;
    TEST_ASSERT_TRUE(inspection_init(&fsm, &config, &services, &io));
    config.score_scale = 0U;
    TEST_ASSERT_FALSE(inspection_init(&fsm, &config, &services, &io));
    config.score_scale = 1000U;
    config.capture_timeout_ms = 1001U;
    TEST_ASSERT_FALSE(inspection_init(&fsm, &config, &services, &io));
    config.capture_timeout_ms = 100U;
    config.neutral_angle = config.pass_angle;
    TEST_ASSERT_TRUE(inspection_init(&fsm, &config, &services, &io));
    config.reject_angle = config.pass_angle;
    TEST_ASSERT_FALSE(inspection_init(&fsm, &config, &services, &io));
    config.reject_angle = 45U;
    config.neutral_angle = 90U;
    config.clear_threshold = config.block_threshold;
    TEST_ASSERT_FALSE(inspection_init(&fsm, &config, &services, &io));
    config.clear_threshold = 1500U;
    config.block_threshold = 4096U;
    TEST_ASSERT_FALSE(inspection_init(&fsm, &config, &services, &io));
    config.block_threshold = 1000U;
    config.clear_threshold = 4096U;
    TEST_ASSERT_FALSE(inspection_init(&fsm, &config, &services, &io));
    config.clear_threshold = 1500U;

    inspection_services_t broken = services;
    broken.capture_request = NULL;
    TEST_ASSERT_FALSE(inspection_init(&fsm, &config, &broken, &io));
    broken = services;
    broken.frame_get = NULL;
    TEST_ASSERT_FALSE(inspection_init(&fsm, &config, &broken, &io));
    broken = services;
    broken.frame_release = NULL;
    TEST_ASSERT_FALSE(inspection_init(&fsm, &config, &broken, &io));
    broken = services;
    broken.infer = NULL;
    TEST_ASSERT_FALSE(inspection_init(&fsm, &config, &broken, &io));
    TEST_ASSERT_EQUAL_STRING("UNKNOWN", inspection_error_name((inspection_error_t)100));
    TEST_ASSERT_EQUAL_STRING("UNKNOWN", inspection_state_name((inspection_state_t)100));
}

static void invalid_frames_are_returned_without_use(void)
{
    for (unsigned invalid = 0U; invalid < 8U; ++invalid)
    {
        setUp();
        switch (invalid)
        {
        case 0U: next_frame.pixels = NULL; break;
        case 1U: next_frame.width = 0U; break;
        case 2U: next_frame.height = 0U; break;
        case 3U: next_frame.stride = 1U; break;
        case 4U: next_frame.bytes = 153601U; break;
        case 5U: next_frame.bytes = 7U; break;
        case 6U: next_frame.format = (inspection_pixel_format_t)99; break;
        default: next_frame.synthetic = false; break;
        }
        manual_begin();
        tick(10U);
        tick(11U);
        TEST_ASSERT_EQUAL(INS_ERR_CAMERA, fsm.error);
        tick(12U);
        TEST_ASSERT_FALSE(borrowed);
        TEST_ASSERT_EQUAL_UINT(1U, releases);
        TEST_ASSERT_EQUAL_UINT(0U, gates);
        TEST_ASSERT_EQUAL_UINT(0U, measures);
    }
}

static void untrusted_predictions_never_move_the_gate(void)
{
    for (unsigned invalid = 0U; invalid < 5U; ++invalid)
    {
        setUp();
        switch (invalid)
        {
        case 0U: infer_result = INS_UNAVAILABLE; break;
        case 1U: prediction.valid = false; break;
        case 2U: prediction.frame_sequence = 72U; break;
        case 3U: prediction.marker_class = 16U; break;
        default: prediction.score_scale = 999U; break;
        }
        manual_begin();
        tick(10U);
        tick(11U);
        tick(12U);
        TEST_ASSERT_EQUAL(invalid == 0U ? INS_ERR_INFERENCE_UNAVAILABLE : INS_ERR_INFERENCE, fsm.error);
        tick(13U);
        TEST_ASSERT_FALSE(borrowed);
        TEST_ASSERT_EQUAL_UINT(0U, gates);
    }
}

static void active_inspection_faults_if_storage_is_lost(void)
{
    manual_begin();
    tick(10U);
    tick(11U);
    TEST_ASSERT_TRUE(borrowed);
    input.storage_ready = false;
    tick(12U);
    TEST_ASSERT_EQUAL(INS_ERR_STORAGE, fsm.error);
    TEST_ASSERT_FALSE(borrowed);
    TEST_ASSERT_EQUAL_UINT(0U, gates);
    TEST_ASSERT_EQUAL_UINT(0U, stores);
    input.storage_ready = true;
    input.console_busy = true;
    tick(13U);
    TEST_ASSERT_EQUAL_UINT(0U, stores);
    input.console_busy = false;
    input.acknowledge = true;
    tick(14U);
    TEST_ASSERT_EQUAL_UINT(1U, stores);
    TEST_ASSERT_EQUAL(INS_IDLE, fsm.state);
}

static void auto_motor_waits_for_capture_and_stops_on_jam(void)
{
    fsm.config.motor_settle_ms = 100U;
    fsm.config.gate_hold_ms = 300U;
    fsm.config.motor_release_ms = 300U;
    prediction.marker_class = 7U;

    input.toggle_mode = true;
    tick(0U);
    TEST_ASSERT_TRUE(motor_enabled);
    input.sensor_raw = 600U;
    tick(10U);
    TEST_ASSERT_FALSE(motor_enabled);
    tick(109U);
    TEST_ASSERT_EQUAL_UINT(0U, requests);
    tick(110U);
    tick(111U);
    tick(112U);
    tick(113U);
    tick(114U);
    TEST_ASSERT_EQUAL(INS_WAIT_CLEAR, fsm.state);
    tick(412U);
    TEST_ASSERT_FALSE(motor_enabled);
    tick(413U);
    TEST_ASSERT_TRUE(motor_enabled);
    TEST_ASSERT_EQUAL_UINT16(45U, angle);

    tick(2614U);
    TEST_ASSERT_EQUAL(INS_ERR_CONVEYOR_JAM, fsm.error);
    TEST_ASSERT_FALSE(motor_enabled);
}

static void auto_ignores_short_beam_blocks_while_running(void)
{
    fsm.config.beam_confirm_ms = 40U;
    input.toggle_mode = true;
    tick(0U);
    input.sensor_raw = 600U;
    tick(10U);
    tick(49U);
    TEST_ASSERT_TRUE(motor_enabled);
    TEST_ASSERT_EQUAL(INS_IDLE, fsm.state);
    input.sensor_raw = 2000U;
    tick(50U);
    TEST_ASSERT_EQUAL_UINT32(0U, fsm.record.sequence);
    TEST_ASSERT_EQUAL_UINT(0U, requests);

    input.sensor_raw = 600U;
    tick(60U);
    tick(99U);
    TEST_ASSERT_TRUE(motor_enabled);
    tick(100U);
    TEST_ASSERT_FALSE(motor_enabled);
    TEST_ASSERT_EQUAL(INS_LIGHT_PREPARE, fsm.state);
    TEST_ASSERT_EQUAL_UINT32(60U, fsm.record.trigger_ms);
    tick(110U);
    TEST_ASSERT_EQUAL_UINT(1U, requests);
}

static void begin_jam_retry(void)
{
    fsm.config.jam_retry_enabled = true;
    fsm.config.motor_release_ms = 300U;
    input.toggle_mode = true;
    tick(0U);
    input.sensor_raw = 600U;
    tick(1U);
    for (uint32_t now = 11U; now <= 16U; ++now) { tick(now); }
    TEST_ASSERT_EQUAL(INS_WAIT_CLEAR, fsm.state);
    tick(2013U);
    TEST_ASSERT_TRUE(motor_enabled);
    tick(2014U);
    TEST_ASSERT_FALSE(motor_enabled);
}

static void jam_retry_preserves_the_original_deadline(void)
{
    begin_jam_retry();
    tick(2113U);
    TEST_ASSERT_FALSE(motor_enabled);
    tick(2114U);
    TEST_ASSERT_TRUE(motor_enabled);
    tick(2414U);
    TEST_ASSERT_TRUE(motor_enabled);
    tick(2514U);
    TEST_ASSERT_EQUAL(INS_WAIT_CLEAR, fsm.state);
    tick(2515U);
    TEST_ASSERT_EQUAL(INS_ERR_CONVEYOR_JAM, fsm.error);
    TEST_ASSERT_FALSE(motor_enabled);
    TEST_ASSERT_EQUAL_UINT(1U, requests);
}

static void jam_retry_recovers_if_the_beam_clears(void)
{
    begin_jam_retry();
    tick(2114U);
    TEST_ASSERT_TRUE(motor_enabled);
    input.sensor_raw = 2000U;
    tick(2115U);
    tick(2414U);
    TEST_ASSERT_EQUAL(INS_IDLE, fsm.state);
    TEST_ASSERT_EQUAL(INS_ERR_NONE, fsm.error);
    TEST_ASSERT_TRUE(motor_enabled);
    TEST_ASSERT_EQUAL_UINT(1U, stores);
}

static void stop_cancels_jam_retry(void)
{
    begin_jam_retry();
    input.stop = true;
    tick(2050U);
    input.stop = false;
    tick(2114U);
    TEST_ASSERT_EQUAL(INS_ERR_STOP, fsm.error);
    TEST_ASSERT_FALSE(motor_enabled);
}

static void auto_motor_requires_readiness_and_stays_off_until_stop_is_acknowledged(void)
{
    input.storage_ready = false;
    input.toggle_mode = true;
    tick(0U);
    TEST_ASSERT_FALSE(motor_enabled);
    input.storage_ready = true;
    tick(1U);
    TEST_ASSERT_TRUE(motor_enabled);
    input.stop = true;
    tick(2U);
    TEST_ASSERT_EQUAL(INS_ERR_STOP, fsm.error);
    TEST_ASSERT_FALSE(motor_enabled);
    input.stop = false;
    tick(3U);
    TEST_ASSERT_FALSE(motor_enabled);
    input.acknowledge = true;
    tick(4U);
    TEST_ASSERT_EQUAL(INS_IDLE, fsm.state);
    TEST_ASSERT_FALSE(motor_enabled);
    tick(5U);
    TEST_ASSERT_TRUE(motor_enabled);
}

static void start_auto_with_uniform_frame(void)
{
    next_frame.pixels = uniform_pixels;
    input.toggle_mode = true;
    tick(0U);
    TEST_ASSERT_TRUE(motor_enabled);
    input.sensor_raw = 800U;
    tick(1U);
    tick(11U);
    tick(12U);
    TEST_ASSERT_EQUAL(INS_CAMERA_RECOVER, fsm.state);
    TEST_ASSERT_FALSE(motor_enabled);
    TEST_ASSERT_TRUE(illuminated);
    TEST_ASSERT_EQUAL_UINT(0U, measures);
    TEST_ASSERT_EQUAL_UINT(0U, gates);
}

static void uniform_frame_is_discarded_then_retried_after_recovery(void)
{
    start_auto_with_uniform_frame();
    tick(13U);
    TEST_ASSERT_EQUAL_UINT(1U, recoveries);
    TEST_ASSERT_EQUAL_UINT(1U, releases);
    TEST_ASSERT_EQUAL(INS_LIGHT_PREPARE, fsm.state);
    next_frame.pixels = pixels;
    tick(23U);
    tick(24U);
    tick(25U);
    tick(26U);
    tick(27U);
    TEST_ASSERT_EQUAL(INS_WAIT_CLEAR, fsm.state);
    TEST_ASSERT_EQUAL_UINT(2U, requests);
    TEST_ASSERT_EQUAL_UINT(1U, recoveries);
    TEST_ASSERT_EQUAL_UINT(1U, measures);
    TEST_ASSERT_EQUAL(INS_PASS, latest.outcome);
    TEST_ASSERT_FALSE(motor_enabled);
}

static void second_uniform_frame_raises_camera_fault_and_keeps_motor_stopped(void)
{
    start_auto_with_uniform_frame();
    tick(13U);
    tick(23U);
    tick(24U);
    TEST_ASSERT_EQUAL(INS_FAULT, fsm.state);
    TEST_ASSERT_EQUAL(INS_ERR_CAMERA, fsm.error);
    tick(25U);
    TEST_ASSERT_EQUAL_UINT(1U, recoveries);
    TEST_ASSERT_EQUAL_UINT(2U, releases);
    TEST_ASSERT_EQUAL_UINT(0U, measures);
    TEST_ASSERT_EQUAL_UINT(0U, gates);
    TEST_ASSERT_FALSE(motor_enabled);
    TEST_ASSERT_EQUAL(INS_ERROR, latest.outcome);
}

static void failed_camera_recovery_does_not_try_to_capture_again(void)
{
    start_auto_with_uniform_frame();
    recovery_result = INS_IO;
    tick(13U);
    TEST_ASSERT_EQUAL(INS_ERR_CAMERA, fsm.error);
    tick(24U);
    TEST_ASSERT_EQUAL_UINT(1U, recoveries);
    TEST_ASSERT_EQUAL_UINT(1U, requests);
    TEST_ASSERT_FALSE(motor_enabled);
    TEST_ASSERT_FALSE(illuminated);
}

static void stop_keeps_frame_while_inference_is_busy(void)
{
    manual_begin();
    tick(10U);
    tick(11U);
    infer_result = INS_BUSY;
    tick(12U);
    TEST_ASSERT_EQUAL(INS_INFER, fsm.state);
    TEST_ASSERT_EQUAL_UINT(0U, gates);

    release_result = INS_BUSY;
    input.stop = true;
    tick(13U);
    TEST_ASSERT_EQUAL(INS_ERR_STOP, fsm.error);
    input.stop = false;
    input.acknowledge = true;
    tick(14U);
    TEST_ASSERT_EQUAL(INS_FAULT, fsm.state);
    TEST_ASSERT_TRUE(borrowed);

    release_result = INS_OK;
    input.acknowledge = true;
    tick(15U);
    TEST_ASSERT_EQUAL(INS_IDLE, fsm.state);
    TEST_ASSERT_FALSE(borrowed);
    TEST_ASSERT_EQUAL(INS_ERROR, latest.outcome);
}

static void stop_drains_async_recovery_before_acknowledgment(void)
{
    start_auto_with_uniform_frame();
    recovery_result = INS_BUSY;
    tick(13U);
    TEST_ASSERT_EQUAL(INS_CAMERA_RECOVER, fsm.state);
    TEST_ASSERT_FALSE(borrowed);

    input.stop = true;
    tick(14U);
    TEST_ASSERT_EQUAL(INS_ERR_STOP, fsm.error);
    TEST_ASSERT_FALSE(inspection_quiescent(&fsm));
    input.stop = false;
    input.sensor_raw = 2000U;
    input.acknowledge = true;
    tick(15U);
    TEST_ASSERT_EQUAL(INS_FAULT, fsm.state);

    recovery_result = INS_OK;
    input.acknowledge = true;
    tick(16U);
    TEST_ASSERT_EQUAL(INS_IDLE, fsm.state);
    TEST_ASSERT_TRUE(inspection_quiescent(&fsm));
    TEST_ASSERT_EQUAL_UINT(1U, requests);
}

static void motor_releases_one_box_while_storage_retains_the_frame(void)
{
    inspection_io_t async_io = io;
    async_io.store_poll = poll_store;
    config.gate_hold_ms = 50U;
    config.motor_release_ms = 30U;
    TEST_ASSERT_TRUE(inspection_init(&fsm, &config, &services, &async_io));
    store_completion = INS_BUSY;
    input.toggle_mode = true;
    tick(0U);
    input.sensor_raw = 800U;
    tick(1U);
    for (uint32_t now = 11U; now <= 15U; ++now) { tick(now); }
    TEST_ASSERT_EQUAL(INS_WAIT_CLEAR, fsm.state);
    TEST_ASSERT_TRUE(borrowed);
    TEST_ASSERT_FALSE(motor_enabled);

    tick(64U);
    TEST_ASSERT_TRUE(motor_enabled);
    input.sensor_raw = 1600U;
    tick(94U);
    TEST_ASSERT_FALSE(motor_enabled);
    TEST_ASSERT_EQUAL_UINT16(90U, angle);
    TEST_ASSERT_TRUE(borrowed);
    TEST_ASSERT_EQUAL_UINT(0U, fsm.completed);
    TEST_ASSERT_EQUAL_UINT(1U, stores);

    input.sensor_raw = 800U;
    tick(3000U);
    TEST_ASSERT_EQUAL_UINT(1U, requests);
    store_completion = INS_OK;
    tick(3001U);
    TEST_ASSERT_EQUAL(INS_IDLE, fsm.state);
    TEST_ASSERT_FALSE(borrowed);
    TEST_ASSERT_EQUAL_UINT(1U, fsm.completed);
    tick(3002U);
    TEST_ASSERT_EQUAL(INS_LIGHT_PREPARE, fsm.state);
}

static void stop_keeps_the_frame_until_the_pending_write_finishes(void)
{
    inspection_io_t async_io = io;
    async_io.store_poll = poll_store;
    TEST_ASSERT_TRUE(inspection_init(&fsm, &config, &services, &async_io));
    store_completion = INS_BUSY;
    to_log();
    tick(14U);
    input.stop = true;
    tick(15U);
    TEST_ASSERT_EQUAL(INS_ERR_STOP, fsm.error);
    TEST_ASSERT_TRUE(borrowed);
    TEST_ASSERT_FALSE(inspection_quiescent(&fsm));
    input.stop = false;
    input.acknowledge = true;
    tick(16U);
    TEST_ASSERT_EQUAL(INS_FAULT, fsm.state);
    TEST_ASSERT_EQUAL_UINT(1U, stores);

    store_completion = INS_OK;
    input.acknowledge = true;
    tick(17U);
    TEST_ASSERT_EQUAL(INS_IDLE, fsm.state);
    TEST_ASSERT_FALSE(borrowed);
    TEST_ASSERT_EQUAL_UINT(2U, stores);
    TEST_ASSERT_EQUAL(INS_ERR_STOP, latest.error);
}

static void failed_pending_write_stops_sorting_and_releases_the_frame(void)
{
    inspection_io_t async_io = io;
    async_io.store_poll = poll_store;
    TEST_ASSERT_TRUE(inspection_init(&fsm, &config, &services, &async_io));
    store_completion = INS_BUSY;
    to_log();
    tick(14U);
    TEST_ASSERT_EQUAL(INS_WAIT_CLEAR, fsm.state);
    TEST_ASSERT_TRUE(borrowed);

    store_completion = INS_IO;
    tick(15U);
    TEST_ASSERT_EQUAL(INS_FAULT, fsm.state);
    TEST_ASSERT_EQUAL(INS_ERR_STORAGE, fsm.error);
    TEST_ASSERT_FALSE(motor_enabled);
    TEST_ASSERT_EQUAL_UINT(0U, fsm.completed);

    tick(16U);
    TEST_ASSERT_FALSE(borrowed);
    TEST_ASSERT_EQUAL_UINT(1U, releases);
    TEST_ASSERT_EQUAL(INS_ERROR, latest.outcome);
    TEST_ASSERT_EQUAL(INS_ERR_STORAGE, latest.error);
}

static void failed_gate_return_keeps_the_fault_until_the_gate_recovers(void)
{
    to_log();
    tick(14U);
    TEST_ASSERT_EQUAL(INS_WAIT_CLEAR, fsm.state);
    gate_ok = false;
    tick(15U);
    TEST_ASSERT_EQUAL(INS_FAULT, fsm.state);
    TEST_ASSERT_EQUAL(INS_ERR_SERVO, fsm.error);
    TEST_ASSERT_FALSE(motor_enabled);

    input.acknowledge = true;
    tick(16U);
    TEST_ASSERT_EQUAL(INS_FAULT, fsm.state);
    gate_ok = true;
    input.acknowledge = true;
    tick(17U);
    TEST_ASSERT_EQUAL(INS_IDLE, fsm.state);
    TEST_ASSERT_EQUAL_UINT16(config.neutral_angle, angle);
}

static void jam_retry_while_a_frame_is_in_the_storage_task(void)
{
    inspection_io_t async_io = io;
    async_io.store_poll = poll_store;
    TEST_ASSERT_TRUE(inspection_init(&fsm, &config, &services, &async_io));
    store_completion = INS_BUSY;
    begin_jam_retry();
    TEST_ASSERT_TRUE(borrowed);
    tick(2114U);
    TEST_ASSERT_TRUE(motor_enabled);
    input.sensor_raw = 2000U;
    tick(2414U);
    TEST_ASSERT_EQUAL(INS_WAIT_CLEAR, fsm.state);
    TEST_ASSERT_FALSE(motor_enabled);
    TEST_ASSERT_TRUE(borrowed);

    store_completion = INS_OK;
    tick(2415U);
    TEST_ASSERT_EQUAL(INS_IDLE, fsm.state);
    TEST_ASSERT_FALSE(borrowed);
    TEST_ASSERT_EQUAL_UINT(1U, fsm.completed);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(metrics_publish_only_after_the_record_is_saved);
    RUN_TEST(manual_inspection_waits_for_beam_and_holds_the_gate);
    RUN_TEST(auto_hysteresis_and_delayed_pass);
    RUN_TEST(reject_and_jam_recovery);
    RUN_TEST(stop_drains_pending_capture_even_after_timeout);
    RUN_TEST(rejects_unknown_prediction_and_saves_frame);
    RUN_TEST(storage_timeout_releases_and_blocks_sorting);
    RUN_TEST(absent_services_and_policy_do_not_actuate);
    RUN_TEST(sensor_high_polarity_and_button_stop);
    RUN_TEST(camera_actuator_and_resource_failures);
    RUN_TEST(rejects_invalid_configuration);
    RUN_TEST(invalid_frames_are_returned_without_use);
    RUN_TEST(untrusted_predictions_never_move_the_gate);
    RUN_TEST(active_inspection_faults_if_storage_is_lost);
    RUN_TEST(auto_motor_waits_for_capture_and_stops_on_jam);
    RUN_TEST(auto_ignores_short_beam_blocks_while_running);
    RUN_TEST(jam_retry_preserves_the_original_deadline);
    RUN_TEST(jam_retry_recovers_if_the_beam_clears);
    RUN_TEST(stop_cancels_jam_retry);
    RUN_TEST(auto_motor_requires_readiness_and_stays_off_until_stop_is_acknowledged);
    RUN_TEST(uniform_frame_is_discarded_then_retried_after_recovery);
    RUN_TEST(second_uniform_frame_raises_camera_fault_and_keeps_motor_stopped);
    RUN_TEST(failed_camera_recovery_does_not_try_to_capture_again);
    RUN_TEST(stop_keeps_frame_while_inference_is_busy);
    RUN_TEST(stop_drains_async_recovery_before_acknowledgment);
    RUN_TEST(motor_releases_one_box_while_storage_retains_the_frame);
    RUN_TEST(stop_keeps_the_frame_until_the_pending_write_finishes);
    RUN_TEST(failed_pending_write_stops_sorting_and_releases_the_frame);
    RUN_TEST(failed_gate_return_keeps_the_fault_until_the_gate_recovers);
    RUN_TEST(jam_retry_while_a_frame_is_in_the_storage_task);
    return UNITY_END();
}
