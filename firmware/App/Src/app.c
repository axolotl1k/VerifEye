#include "app.h"
#include "console.h"
#include "inspection.h"
#include "measurements.h"
#include "storage.h"
#include "storage_work.h"
#ifndef INSPECTION_SIMULATION
#if INFERENCE_DIAGNOSTIC
#include "inference_diagnostic.h"
#endif
#if INFERENCE_LIVE
#include "camera_work.h"
#include "platform_monitor.h"
#endif
#include "camera_service.h"
#endif

#include "servo.h"
#include "photoresistor.h"
#include "button.h"
#include "backlight.h"
#include "w25q64.h"
#include "ov5640.h"

#include "platform_servo.h"
#include "platform_adc.h"
#include "platform_buttons.h"
#include "platform_leds.h"
#include "platform_motor.h"
#include "platform_backlight.h"
#include "platform_flash.h"
#include "platform_camera.h"
#include "platform_uart.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#ifndef CAMERA_DIAGNOSTIC_COLOR_BARS
#define CAMERA_DIAGNOSTIC_COLOR_BARS 0
#endif
#if CAMERA_DIAGNOSTIC_COLOR_BARS != 0 && CAMERA_DIAGNOSTIC_COLOR_BARS != 1
#error CAMERA_DIAGNOSTIC_COLOR_BARS_must_be_0_or_1
#endif

#define W25Q64_EXPECTED_JEDEC_ID (0xEF4017U)
#define MANUAL_CALIBRATION_LIGHT_PERCENT 50U
#define INSPECTION_LIGHT_PERCENT 100U
#define AUTO_CAPTURE_MIN_LIGHT_PERCENT 50U
#define BEAM_LIGHT_SETTLE_MS 100U
#define GATE_PASS_ANGLE 90U
#define GATE_REJECT_ANGLE 45U
#define GATE_IDLE_ANGLE GATE_PASS_ANGLE
#define GATE_HOLD_MS 300U
#define MOTOR_SETTLE_MS 100U
#define MOTOR_RELEASE_MS 300U
#define JAM_TIMEOUT_MS 2500U
#define BEAM_CONFIRM_MS 40U

static servo_t servo;
static photoresistor_t photoresistor;
static backlight_t backlight;
static w25q64_t flash;
static ov5640_t camera; /* Read-only ID checks; configuration belongs to camera_service. */
#ifndef INSPECTION_SIMULATION
static uint32_t camera_reported_sequence;
#if INFERENCE_LIVE
static enum { MODEL_CHECK_IDLE, MODEL_CHECK_WAIT_SENSOR, MODEL_CHECK_CAPTURING, MODEL_CHECK_INFER } model_check;
static uint32_t camera_initialized_ms;
static uint32_t model_check_sequence, model_check_capture_us;
static uint64_t model_check_started_us;
#endif
#endif

static button_t trigger_button;
static button_t mode_button;
static storage_result_t storage_state;
static inspection_t inspection;
static atomic_bool motion_cycle_active;
static uint32_t last_adc_ms, mode_pressed_ms, beam_light_started_ms, beam_light_restored_ms;
static uint32_t adc_sample_cycles, trigger_edge_cycles, mode_edge_cycles;
static uint32_t mode_press_ms, mode_press_cycles, stop_press_ms, stop_press_cycles;
static bool stop_measure_pending;
static bool storage_remount_attempted, storage_remount_pending;
static uint16_t sensor_raw;
static bool sensor_sampled, sensor_ok, mode_stop;
static bool manual_inspection_light, beam_light_settling;
static uint8_t manual_light_percent;
static enum { AUTO_LIGHT_FIXED, AUTO_LIGHT_ADAPTIVE, AUTO_LIGHT_RESTORING } auto_light_state;

static const inspection_config_t inspection_config = {
    .sensor_calibrated = false,
    .blocked_when_low = false,
    .block_threshold = 3000U,
    .clear_threshold = 2200U,
#ifdef INSPECTION_SIMULATION
    .allowed_markers = 1U,
#else
    .allowed_markers = 0U,
#endif
    .pass_angle = GATE_PASS_ANGLE,
    .reject_angle = GATE_REJECT_ANGLE,
    .neutral_angle = GATE_IDLE_ANGLE,
    .score_scale = 1000U,
    .settle_ms = BEAM_LIGHT_SETTLE_MS,
    .gate_hold_ms = GATE_HOLD_MS,
    .motor_settle_ms = MOTOR_SETTLE_MS,
    .motor_release_ms = MOTOR_RELEASE_MS,
    .jam_timeout_ms = JAM_TIMEOUT_MS,
    .jam_retry_enabled = true,
    .beam_confirm_ms = BEAM_CONFIRM_MS,
#if INFERENCE_LIVE && !defined(INSPECTION_SIMULATION)
    .capture_timeout_ms = 250U,
#else
    .capture_timeout_ms = 100U,
#endif
    .storage_timeout_ms = 500U,
};

static bool flash_run_self_test(uint32_t *out_id)
{
    uint32_t id = 0U;
    const bool id_read = w25q64_read_id(&flash, &id);

    if (out_id != NULL)
    {
        *out_id = id;
    }

    return id_read && id == W25Q64_EXPECTED_JEDEC_ID;
}

static bool console_flash_ready(void)
{
    return flash_run_self_test(NULL);
}

static bool set_gate(uint16_t angle)
{
    return servo_set_angle(&servo, angle);
}

static void select_beam_thresholds(bool calibrated)
{
    inspection.config.sensor_calibrated = calibrated;
    inspection.beam_known = false;
    inspection.blocked = false;
    inspection.armed = false;
    sensor_sampled = false;
}

static bool set_calibration_light(uint8_t percent)
{
    if (!backlight_set_percent(&backlight, percent)) { return false; }
    manual_light_percent = percent;
    const bool calibrated = percent == MANUAL_CALIBRATION_LIGHT_PERCENT;
    if (inspection.config.sensor_calibrated != calibrated) { select_beam_thresholds(calibrated); }
    return true;
}

static bool prepare_mode_switch(uint32_t now_ms)
{
    const bool automatic = !inspection.automatic;
    if (!backlight_set_percent(&backlight, automatic ? INSPECTION_LIGHT_PERCENT : 0U))
    {
        printf("[INSPECTION] error=ERR_LIGHT check=mode_switch\r\n");
        fflush(stdout);
        return false;
    }

    manual_light_percent = 0U;
    auto_light_state = AUTO_LIGHT_FIXED;
    select_beam_thresholds(false);
    beam_light_settling = automatic;
    beam_light_started_ms = now_ms;
    return true;
}

static bool auto_inspection_light(uint16_t ambient, bool enabled, uint32_t now_ms)
{
    if (enabled)
    {
        const unsigned darkness = inspection.config.blocked_when_low ? 4095U - ambient : ambient;
        const unsigned range = INSPECTION_LIGHT_PERCENT - AUTO_CAPTURE_MIN_LIGHT_PERCENT;
        const uint8_t percent = (uint8_t)(AUTO_CAPTURE_MIN_LIGHT_PERCENT + range * darkness / 4095U);
        if (!backlight_set_percent(&backlight, percent)) { return false; }
        if (percent != INSPECTION_LIGHT_PERCENT) { auto_light_state = AUTO_LIGHT_ADAPTIVE; }
    }
    else if (auto_light_state == AUTO_LIGHT_ADAPTIVE)
    {
        if (!backlight_set_percent(&backlight, INSPECTION_LIGHT_PERCENT)) { return false; }
        auto_light_state = AUTO_LIGHT_RESTORING;
        beam_light_restored_ms = now_ms;
    }
    return true;
}

static bool inspection_light(uint16_t ambient, bool enabled, uint32_t now_ms)
{
    if (inspection.automatic) { return auto_inspection_light(ambient, enabled, now_ms); }
    if (!enabled) { return true; }
    if (!backlight_set_percent(&backlight, INSPECTION_LIGHT_PERCENT)) { return false; }
    manual_inspection_light = true;
    select_beam_thresholds(false);
    return true;
}

static void restore_manual_light(void)
{
    manual_inspection_light = false;
    const bool restored = backlight_set_percent(&backlight, manual_light_percent);
    select_beam_thresholds(restored && manual_light_percent == MANUAL_CALIBRATION_LIGHT_PERCENT);
    if (!restored)
    {
        printf("[INSPECTION] error=ERR_LIGHT check=manual_restore\r\n");
        fflush(stdout);
    }
}

static void inspection_led(inspection_led_t led)
{
    platform_leds_set(led == INS_LED_PASS, led == INS_LED_BUSY,
                      led == INS_LED_REJECT || led == INS_LED_FAULT || storage_state != STORAGE_OK);
    if (led == INS_LED_FAULT && stop_measure_pending)
    {
        measurements_reaction(MEASURE_STOP, stop_press_ms, stop_press_cycles);
        stop_measure_pending = false;
    }
}

static inspection_result_t store_result(storage_result_t result)
{
    if (result == STORAGE_OK) { return INS_OK; }
    if (result == STORAGE_IO || result == STORAGE_NO_SPACE || result == STORAGE_CORRUPT ||
        result == STORAGE_READ_ONLY || result == STORAGE_NOT_MOUNTED)
    {
        storage_state = result;
    }
    return INS_IO;
}

static void recover_storage(bool console_active)
{
    if (!storage_remount_pending)
    {
        if (inspection.state != INS_FAULT)
        {
            storage_remount_attempted = false;
            return;
        }
        if (storage_remount_attempted || console_active || !platform_storage_mounted() ||
            (storage_state != STORAGE_IO && storage_state != STORAGE_CORRUPT &&
             storage_state != STORAGE_READ_ONLY) || !storage_work_submit_remount())
        {
            return;
        }
        storage_remount_attempted = true;
        storage_remount_pending = true;
    }

    storage_work_result_t result;
    if (!storage_work_take_result(&result)) { return; }
    storage_remount_pending = false;
    const storage_result_t previous = storage_state;
    storage_state = result.status;
    printf("[STORAGE] remount from=%s status=%s duration_ms=%lu\r\n",
           storage_result_text(previous), storage_result_text(storage_state), (unsigned long)result.elapsed_ms);
    fflush(stdout);
}

static inspection_result_t store_inspection(const inspection_record_t *record,
                                             const inspection_frame_t *frame)
{
    if (storage_state != STORAGE_OK || platform_storage_read_only()) { return INS_BUSY; }
    const inspection_prediction_t *prediction = &record->prediction;
    const bool has_score = prediction->valid || record->outcome == INS_REJECT;
    const storage_sort_record_t row = {
        .sequence = record->sequence, .trigger_ms = record->trigger_ms,
        .completed_ms = record->completed_ms,
        .marker_class_id = prediction->valid && prediction->marker_class < 16U ?
                           prediction->marker_class : STORAGE_MARKER_UNKNOWN,
        .outcome = record->outcome == INS_PASS ? STORAGE_SORT_PASS :
                   record->outcome == INS_REJECT ? STORAGE_SORT_REJECT : STORAGE_SORT_ERROR,
        .peak_score = has_score ? prediction->peak_score : 0,
        .score_scale = has_score ? prediction->score_scale : 0U,
        .error_name = record->error == INS_ERR_NONE ? NULL : inspection_error_name(record->error),
    };
    storage_rgb565_frame_t defect;
    const bool save_frame = frame != NULL && record->outcome == INS_REJECT;
    if (save_frame)
    {
        defect = (storage_rgb565_frame_t){
            .pixels = frame->pixels, .bytes = frame->bytes, .sequence = frame->sequence,
            .captured_ms = frame->captured_ms, .width = frame->width, .height = frame->height,
            .stride = frame->stride,
        };
    }
    return storage_work_submit_record(&row, save_frame ? &defect : NULL) ? INS_OK : INS_BUSY;
}

static inspection_result_t poll_inspection_store(void)
{
    storage_work_result_t result;
    if (!storage_work_take_result(&result)) { return INS_BUSY; }
    measurements_flash_write(result.started_ms, result.started_cycles, result.elapsed_cycles);
    return store_result(result.status);
}

static const inspection_io_t inspection_io = {
    .light = inspection_light,
    .gate = set_gate,
    .motor = platform_motor_set_enabled,
    .store = store_inspection,
    .store_poll = poll_inspection_store,
    .indicate = inspection_led,
#if INFERENCE_LIVE && !defined(INSPECTION_SIMULATION)
    .now_ms = platform_camera_now_ms,
#endif
};

#ifndef INSPECTION_SIMULATION
static bool camera_diagnostic_init(void)
{
    camera_reported_sequence = 0U;
    ve_result_t camera_status = camera_service_init();
#if CAMERA_DIAGNOSTIC_COLOR_BARS
    if (camera_status == VE_OK)
        camera_status = camera_service_set_color_bars(true);
#endif
    printf("CAMERA INIT result=%u sensor_error=%lu reg=0x%04lX expected=0x%02lX observed=0x%02lX\r\n",
           (unsigned)camera_status, (unsigned long)g_camera_debug.sensor_error,
           (unsigned long)g_camera_debug.failed_register,
           (unsigned long)g_camera_debug.expected_register_value,
           (unsigned long)g_camera_debug.observed_register_value);
#if INFERENCE_LIVE
    camera_initialized_ms = platform_camera_now_ms();
#else
    if (camera_status == VE_OK)
        g_camera_debug.command = CAMERA_DEBUG_CAPTURE;
#endif
    fflush(stdout);
    return camera_status == VE_OK;
}

#if INFERENCE_LIVE
static bool camera_diagnostics_busy(void)
{
    return model_check != MODEL_CHECK_IDLE || camera_work_active() || g_camera_debug.state == CAMERA_CAPTURING ||
           g_camera_debug.state == CAMERA_FRAME_READY;
}

static void model_check_error(const char *stage, ve_result_t status)
{
    printf("MODEL CHECK ERROR stage=%s status=%u\r\n", stage, (unsigned)status);
    fflush(stdout);
}

static void model_check_process(uint32_t now_ms)
{
    if (platform_monitor_take_infer()) {
        if (model_check == MODEL_CHECK_IDLE && !inspection.automatic && !console_snapshot_active() &&
            inspection.state == INS_IDLE && inspection_quiescent(&inspection))
            model_check = MODEL_CHECK_WAIT_SENSOR;
        else
            model_check_error("request", VE_BUSY);
    }

    if (model_check == MODEL_CHECK_WAIT_SENSOR) {
        if (console_snapshot_active()) {
            model_check_error("request", VE_BUSY);
            model_check = MODEL_CHECK_IDLE;
            return;
        }
        if ((uint32_t)(now_ms - camera_initialized_ms) < 500U) return; /* Sensor auto exposure. */
        const ve_result_t started = camera_work_capture();
        if (started == VE_OK) {
            model_check = MODEL_CHECK_CAPTURING;
        } else {
            model_check_error("capture", started);
            model_check = MODEL_CHECK_IDLE;
        }
    }

    if (model_check == MODEL_CHECK_CAPTURING) {
        ve_frame_t frame;
        const ve_result_t ready = camera_work_get_frame(&frame);
        if (ready == VE_NOT_READY) return;
        if (ready != VE_OK) {
            model_check = MODEL_CHECK_IDLE;
            model_check_error("capture", ready);
            return;
        }
        model_check_sequence = frame.sequence;
        model_check_capture_us = g_camera_debug.capture_elapsed_us;
        model_check_started_us = g_camera_debug.started_at_us;
        model_check = MODEL_CHECK_INFER;
    }
    if (model_check != MODEL_CHECK_INFER) return;

    inference_result_t result;
    const ve_result_t status = camera_work_infer(model_check_sequence, &result);
    if (status == VE_BUSY) return;
    model_check = MODEL_CHECK_IDLE;
    const uint32_t request_to_result_ms = (uint32_t)((platform_camera_now_us() - model_check_started_us) / 1000U);
    const ve_result_t released = camera_work_release(model_check_sequence);
    if (status != VE_OK || released != VE_OK) {
        model_check_error(status != VE_OK ? "inference" : "release",
                          status != VE_OK ? status : released);
        return;
    }
    printf("MODEL CHECK OK seq=%lu class=%u name=%s score_permille=%u capture_us=%lu preprocess_us=%lu invoke_us=%lu total_ms=%lu\r\n",
           (unsigned long)result.frame_sequence, (unsigned)result.class_id, result.class_name,
           (unsigned)result.peak_score_permille,
           (unsigned long)model_check_capture_us, (unsigned long)result.preprocess_us,
           (unsigned long)result.invoke_us, (unsigned long)request_to_result_ms);
    fflush(stdout);
}
#endif

static void camera_diagnostic_poll(void)
{
#if INFERENCE_LIVE
    if (camera_work_active()) { return; }
#endif
    uint32_t camera_command = g_camera_debug.command;
#if INFERENCE_LIVE
    if (camera_command != 0U && (inspection.automatic || model_check != MODEL_CHECK_IDLE ||
        inspection.state != INS_IDLE || !inspection_quiescent(&inspection) || console_snapshot_active()))
    {
        g_camera_debug.command = 0U;
        g_camera_debug.command_result = VE_BUSY;
    }
    else
#endif
    {
#if !INFERENCE_LIVE
        camera_service_process();
#endif
        camera_diagnostic_process();
    }

    if (camera_command != 0U)
    {
        printf("CAMERA CMD=%lu result=%lu state=%lu\r\n",
               (unsigned long)camera_command,
               (unsigned long)g_camera_debug.command_result,
               (unsigned long)g_camera_debug.state);
        fflush(stdout);
    }
    if ((g_camera_debug.state == CAMERA_FRAME_READY ||
         g_camera_debug.state == CAMERA_FAILED) &&
        g_camera_debug.sequence != camera_reported_sequence)
    {
        camera_reported_sequence = g_camera_debug.sequence;
        if (g_camera_debug.state == CAMERA_FRAME_READY)
            printf("CAMERA TIMING seq=%lu valid=%lu wait_vsync_us=%lu vsync_dma_us=%lu\r\n",
                   (unsigned long)g_camera_debug.sequence, (unsigned long)g_camera_debug.timing_valid,
                   (unsigned long)g_camera_debug.wait_vsync_us, (unsigned long)g_camera_debug.vsync_dma_us);
        printf("CAMERA DONE state=%lu result=%lu seq=%lu addr=0x%08lX bytes=%lu capture_us=%lu guards=%lu/%lu events=%lu remaining=%lu dcmi=%lu dma=%lu\r\n",
               (unsigned long)g_camera_debug.state,
               (unsigned long)g_camera_debug.result,
               (unsigned long)g_camera_debug.sequence,
               (unsigned long)g_camera_debug.buffer_address,
               (unsigned long)g_camera_debug.payload_bytes,
               (unsigned long)g_camera_debug.capture_elapsed_us,
               (unsigned long)g_camera_debug.guard_before_ok,
               (unsigned long)g_camera_debug.guard_after_ok,
               (unsigned long)g_camera_debug.events,
               (unsigned long)g_camera_debug.remaining_words,
               (unsigned long)g_camera_debug.dcmi_error,
               (unsigned long)g_camera_debug.dma_error);
        fflush(stdout);
    }
}

#endif

bool app_init(void)
{
    atomic_store(&motion_cycle_active, false);
    if (!w25q64_init(&flash, platform_flash_get_ops()))
    {
        return false;
    }

    if (!ov5640_init(&camera, platform_camera_get_ops()))
    {
        return false;
    }

    if (!servo_init(&servo, platform_servo_set_pulse_us))
    {
        return false;
    }

    if (!photoresistor_init(&photoresistor,
                            platform_adc_read_raw,
                            3300U))
    {
        return false;
    }

    if (!backlight_init(&backlight,
                         platform_backlight_set_pulse_ticks,
                         platform_backlight_get_period_ticks()))
    {
        return false;
    }

    if (!backlight_set_percent(&backlight, 0U))
    {
        return false;
    }

    if (!platform_backlight_start())
    {
        return false;
    }

    platform_leds_set(false, false, false);

    platform_camera_power_on();

    uint16_t cam_id = 0U;
    const bool camera_ok = ov5640_read_id(&camera, &cam_id) &&
                           cam_id == OV5640_CHIP_ID;

    uint32_t flash_id = 0U;
    const bool flash_ok = flash_run_self_test(&flash_id);

    storage_state = flash_ok ? storage_init(&flash) : STORAGE_IO;
    const bool storage_ok = storage_state == STORAGE_OK;
    if (!storage_ok) { platform_leds_set(false, false, true); }

    inspection_config_t config = inspection_config;
    if (storage_ok)
    {
        storage_result_t saved = storage_load_settings(&config);
        if (saved == STORAGE_OK &&
            (!inspection_motion_config_valid(&config) || !inspection_beam_config_valid(&config)))
        {
            saved = STORAGE_INVALID;
        }
        if (saved != STORAGE_OK)
        {
            config = inspection_config;
            if (saved != STORAGE_NOT_FOUND)
            {
                printf("[SETTINGS] load=%s defaults=1\r\n", storage_result_text(saved));
            }
        }
    }
    if (!servo_set_angle(&servo, config.neutral_angle)) { return false; }

    uint16_t startup_raw = 0U, startup_mv = 0U;
    const bool adc_ok = photoresistor_read(&photoresistor, &startup_raw, &startup_mv) && startup_raw <= 4095U;
    const bool uart_ok = platform_uart_start();
    const bool servo_ok = platform_servo_start();
    const bool bring_up_ok = camera_ok && flash_ok && storage_ok && adc_ok && uart_ok && servo_ok;

    printf("\r\n============================================================\r\n");
    printf("                 VerifEye - STARTUP SELF-TEST                \r\n");
    printf("============================================================\r\n");
    printf(" Camera    | status=%-5s id=0x%04X check=chip_id\r\n",
           camera_ok ? "OK" : "ERROR", (unsigned int)cam_id);
    printf(" Flash     | status=%-5s id=0x%06lX check=chip_id\r\n",
           flash_ok ? "OK" : "ERROR", (unsigned long)flash_id);
    printf(" LittleFS  | status=%s check=mount_and_directories\r\n",
           storage_result_text(storage_state));
    printf(" Photo ADC | status=%-5s check=sample\r\n", adc_ok ? "OK" : "ERROR");
    printf(" USART2    | status=%-5s check=rx_start baud=115200\r\n",
           uart_ok ? "OK" : "ERROR");
    printf(" Servo     | status=%-5s check=pwm_start target_deg=%u\r\n",
           servo_ok ? "OK" : "ERROR", (unsigned)config.neutral_angle);
    printf("------------------------------------------------------------\r\n");
    printf(" Bring-up  | status=%s\r\n",
           bring_up_ok ? "OK" : "ERROR");
    printf("============================================================\r\n\r\n");

    fflush(stdout);

    char startup[160];
    (void)snprintf(startup, sizeof(startup),
                   "STAT startup camera=%s flash=%s littlefs=%s servo=%s result=%s\r\n",
                   camera_ok ? "OK" : "ERROR", flash_ok ? "OK" : "ERROR",
                   storage_result_text(storage_state), servo_ok ? "OK" : "ERROR",
                   bring_up_ok ? "OK" : "DEGRADED");
    const bool report_ok = platform_uart_log_write_bytes(startup, strlen(startup));
    if (!report_ok) {
        printf("[USART3 TX] status=ERROR check=startup_report\r\n");
        fflush(stdout);
    }

    platform_button_event_t trigger, mode;
    platform_buttons_init(&trigger, &mode);
    button_init(&trigger_button, trigger.pressed, trigger.changed_at_ms, PLATFORM_BUTTON_DEBOUNCE_MS);
    button_init(&mode_button, mode.pressed, mode.changed_at_ms, PLATFORM_BUTTON_DEBOUNCE_MS);

#ifndef INSPECTION_SIMULATION
#if INFERENCE_DIAGNOSTIC
    inference_diagnostic_run();
#endif
#if INFERENCE_LIVE
    inference_setup_t setup;
    platform_inference_init(&setup);
    printf("AI LIVE init=%u allocation=%u arena=%lu Hz=%lu ICache=%u DCache=%u DWT=%u\r\n",
           (unsigned)setup.init, (unsigned)setup.allocation, (unsigned long)setup.arena_used,
           (unsigned long)setup.clock_hz, (unsigned)setup.icache, (unsigned)setup.dcache,
           (unsigned)setup.cycle_counter_enabled);
    fflush(stdout);
#endif
#if INFERENCE_LIVE
    const bool camera_ready = servo_ok && camera_diagnostic_init();
    const inspection_services_t *services = inspection_live_services_init(
        camera_ready, setup.init == INFERENCE_OK && setup.allocation == INFERENCE_OK);
    model_check = MODEL_CHECK_IDLE;
    if (servo_ok) platform_monitor_start();
#else
    if (servo_ok) (void)camera_diagnostic_init();
#endif
#endif
#if !INFERENCE_LIVE || defined(INSPECTION_SIMULATION)
    const inspection_services_t *services = &inspection_services;
#endif

    manual_light_percent = 0U;
    manual_inspection_light = false;
    beam_light_settling = false;
    auto_light_state = AUTO_LIGHT_FIXED;
    sensor_sampled = false;
    sensor_ok = false;
    sensor_raw = 0U;
    mode_stop = mode.pressed;
    mode_pressed_ms = mode.changed_at_ms;
    mode_press_ms = mode.changed_at_ms;
    mode_press_cycles = mode.changed_at_cycles;
    stop_measure_pending = false;
    storage_remount_attempted = storage_remount_pending = false;
    const bool inspection_ok = inspection_init(&inspection, &config,
                                               services, &inspection_io);
    if (inspection_ok)
    {
        console_init(&storage_state, &inspection, console_flash_ready, set_gate, set_calibration_light);
    }
    return servo_ok && uart_ok && report_ok && inspection_ok;
}

static app_adc_sample_t read_adc(uint32_t now_ms, bool dedicated_task)
{
    app_adc_sample_t sample = {.sampled_ms = now_ms};
    const uint32_t started = measurements_adc_start(now_ms);
    uint16_t voltage_mv;
    sample.ok = photoresistor_read(&photoresistor, &sample.raw, &voltage_mv);
    sample.sampled_cycles = dedicated_task ? measurements_adc_end(started) : measurements_task_end(MEASURE_ADC, started);
    return sample;
}

app_adc_sample_t app_adc_sample(uint32_t now_ms)
{
    return read_adc(now_ms, true);
}

bool app_motion_cycle_active(void)
{
    return atomic_load(&motion_cycle_active);
}

static bool adc_settled(uint32_t now_ms, uint32_t started_ms, uint32_t delay_ms, const app_adc_sample_t *sample)
{
    const uint32_t elapsed = now_ms - started_ms;
    return elapsed >= delay_ms && (sample == NULL || now_ms - sample->sampled_ms <= elapsed - delay_ms);
}

static void process(uint32_t now_ms, const app_adc_sample_t *sample)
{
    uint32_t section_started = measurements_loop_start(now_ms);
#ifndef INSPECTION_SIMULATION
    camera_diagnostic_poll();
#if INFERENCE_LIVE
    model_check_process(now_ms);
#endif
#endif
    (void)measurements_task_end(MEASURE_DIAGNOSTICS, section_started);

    if (beam_light_settling && adc_settled(now_ms, beam_light_started_ms, BEAM_LIGHT_SETTLE_MS, sample))
    {
        beam_light_settling = false;
        select_beam_thresholds(true);
    }
    if (auto_light_state == AUTO_LIGHT_RESTORING &&
        adc_settled(now_ms, beam_light_restored_ms, BEAM_LIGHT_SETTLE_MS, sample))
    {
        auto_light_state = AUTO_LIGHT_FIXED;
        sensor_sampled = false;
    }
    const bool manual_settling = manual_inspection_light && inspection.state == INS_LIGHT_PREPARE &&
                                 !inspection.config.sensor_calibrated;
    if (manual_settling && adc_settled(now_ms, inspection.entered_ms, inspection.config.settle_ms, sample))
    {
        select_beam_thresholds(true);
    }
    const bool awaiting_manual_sample = sample != NULL && manual_settling && !inspection.config.sensor_calibrated;
    app_adc_sample_t polled;
    if (sample == NULL && (!sensor_sampled || now_ms - last_adc_ms >= APP_ADC_PERIOD_MS))
    {
        polled = read_adc(now_ms, false);
        sample = &polled;
    }
    if (sample != NULL)
    {
        sensor_ok = sample->ok;
        if (sensor_ok) { sensor_raw = sample->raw; }
        adc_sample_cycles = sample->sampled_cycles;
        sensor_sampled = true;
        last_adc_ms = sample->sampled_ms;
    }

    section_started = measurements_mark();
    platform_button_event_t trigger, mode;
    platform_buttons_take_events(&trigger, &mode);
    if (trigger.changed)
    {
        button_on_edge(&trigger_button, trigger.pressed, trigger.changed_at_ms);
        trigger_edge_cycles = trigger.changed_at_cycles;
    }
    if (mode.changed)
    {
        button_on_edge(&mode_button, mode.pressed, mode.changed_at_ms);
        mode_edge_cycles = mode.changed_at_cycles;
    }

    const bool trigger_pressed = button_process(&trigger_button, now_ms);
    if (trigger_pressed)
    {
        measurements_reaction(MEASURE_TRIGGER, trigger_button.changed_at_ms, trigger_edge_cycles);
    }
    const bool mode_was_pressed = mode_button.stable;
    const bool mode_pressed = button_process(&mode_button, now_ms);
    if (mode_pressed)
    {
        mode_pressed_ms = now_ms;
        mode_press_ms = mode_button.changed_at_ms;
        mode_press_cycles = mode_edge_cycles;
        mode_stop = inspection_active(&inspection);
    }
    if (mode_button.stable && (uint32_t)(now_ms - mode_pressed_ms) >= APP_MODE_STOP_HOLD_MS)
    {
        mode_stop = true;
    }

    platform_motor_stop_t stop_event;
    const bool fast_stop = platform_motor_take_stop(&stop_event);
    if (fast_stop)
    {
        measurements_reaction_at(MEASURE_STOP, stop_event.edge_ms, stop_event.edge_cycles,
                                 stop_event.stopped_ms, stop_event.stopped_cycles);
    }

#if INFERENCE_LIVE && !defined(INSPECTION_SIMULATION)
    const bool diagnostic_busy = !inspection.automatic && camera_diagnostics_busy();
#else
    const bool diagnostic_busy = false;
#endif
    const bool mode_released = mode_was_pressed && !mode_button.stable;
    const bool mode_requested = mode_released && !mode_stop && !fast_stop && !diagnostic_busy &&
                                !console_snapshot_active() && inspection.state == INS_IDLE;
    const bool toggle_mode = mode_requested && sensor_ok && prepare_mode_switch(now_ms);
    if (manual_light_percent != 0U && !manual_inspection_light && (mode_stop || fast_stop || !sensor_ok))
    {
        (void)set_calibration_light(0U);
    }
    const inspection_input_t input = {
        .sensor_ok = sensor_ok,
        .beam_sample_paused = auto_light_state != AUTO_LIGHT_FIXED || awaiting_manual_sample,
        .storage_ready = !storage_remount_pending && storage_state == STORAGE_OK && !platform_storage_read_only(),
        .console_busy = console_busy() || diagnostic_busy,
        .trigger = trigger_pressed,
        .acknowledge = trigger_pressed && !mode.pressed,
        .toggle_mode = toggle_mode,
        .stop = fast_stop || (mode_button.stable && mode_stop) ||
                (mode.completed_press && inspection_active(&inspection)),
        .sensor_raw = sensor_raw,
    };
    if (mode_released) { mode_stop = false; }

    const inspection_error_t previous_error = inspection.error;
    const bool previous_mode = inspection.automatic;
    const inspection_state_t previous_state = inspection.state;
    if (input.stop && !fast_stop && previous_state != INS_FAULT && measurements_active())
    {
        const bool completed = mode.completed_press;
        stop_press_ms = completed ? mode.completed_press_at_ms : mode_press_ms;
        stop_press_cycles = completed ? mode.completed_press_at_cycles : mode_press_cycles;
        stop_measure_pending = true;
    }
    section_started = measurements_task_end(MEASURE_BUTTONS, section_started);
    inspection_process(&inspection, &input, now_ms);
    atomic_store(&motion_cycle_active, inspection_active(&inspection));
    if (previous_state == INS_FAULT && inspection.state == INS_IDLE)
    {
        platform_motor_acknowledge_stop();
    }
    if (inspection.automatic && previous_state == INS_IDLE && inspection.state == INS_LIGHT_PREPARE)
    {
        measurements_reaction(MEASURE_BEAM_SAMPLE, last_adc_ms, adc_sample_cycles);
    }
    if (previous_state == INS_WAIT_CLEAR && inspection.state == INS_IDLE)
    {
        measurements_cycle_complete(inspection.record.trigger_ms);
    }
    if (manual_inspection_light && (inspection.state == INS_IDLE ||
        (inspection.state == INS_FAULT && inspection.error != INS_ERR_CONVEYOR_JAM)))
    {
        restore_manual_light();
    }
    if (inspection.error != previous_error || inspection.automatic != previous_mode)
    {
        printf("[INSPECTION] state=%s mode=%s error=%s\r\n", inspection_state_name(inspection.state),
               inspection.automatic ? "AUTO" : "MANUAL", inspection_error_name(inspection.error));
        fflush(stdout);
    }

    recover_storage(input.console_busy);
    storage_result_t previous_storage = storage_state;
    (void)measurements_task_end(MEASURE_FSM, section_started);
    console_process_app();
    if (inspection.state == INS_IDLE && previous_storage != storage_state) { inspection_led(INS_LED_IDLE); }
}

void app_process_with_adc(uint32_t now_ms, const app_adc_sample_t *sample)
{
    process(now_ms, sample);
}

void app_process(uint32_t now_ms)
{
    process(now_ms, NULL);
}
