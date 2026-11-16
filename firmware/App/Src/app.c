#include "app.h"
#include "console.h"
#include "inspection.h"
#include "storage.h"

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
#include "platform_backlight.h"
#include "platform_flash.h"
#include "platform_camera.h"
#include "platform_uart.h"

#include <stdio.h>
#include <string.h>

#define W25Q64_EXPECTED_JEDEC_ID (0xEF4017U)
#define BEAM_LIGHT_PERCENT 50U
#define BEAM_LIGHT_SETTLE_MS 100U

static servo_t servo;
static photoresistor_t photoresistor;
static backlight_t backlight;
static w25q64_t flash;
static ov5640_t camera;

static button_t trigger_button;
static button_t mode_button;
static storage_result_t storage_state;
static inspection_t inspection;
static uint32_t last_adc_ms, mode_pressed_ms, beam_light_started_ms;
static uint16_t sensor_raw;
static bool sensor_sampled, sensor_ok, mode_stop;
static bool calibration_light, beam_light_settling;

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
    .pass_angle = 135U,
    .reject_angle = 45U,
    .neutral_angle = 90U,
    .score_scale = 1000U,
    .settle_ms = 10U,
    .capture_timeout_ms = 100U,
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
    calibration_light = percent != 0U;
    const bool calibrated = percent == BEAM_LIGHT_PERCENT;
    if (inspection.config.sensor_calibrated != calibrated) { select_beam_thresholds(calibrated); }
    return true;
}

static bool prepare_mode_switch(uint32_t now_ms)
{
    const bool automatic = !inspection.automatic;
    if (!backlight_set_percent(&backlight, automatic ? BEAM_LIGHT_PERCENT : 0U))
    {
        printf("[INSPECTION] error=ERR_LIGHT check=mode_switch\r\n");
        fflush(stdout);
        return false;
    }

    calibration_light = false;
    select_beam_thresholds(false);
    beam_light_settling = automatic;
    beam_light_started_ms = now_ms;
    return true;
}

static bool inspection_light(uint16_t ambient, bool enabled)
{
    if (inspection.automatic) { return backlight_set_percent(&backlight, BEAM_LIGHT_PERCENT); }

    uint8_t percent = 0U;
    if (enabled)
    {
        uint16_t darkness = inspection_config.blocked_when_low ? 4095U - ambient : ambient;
        percent = (uint8_t)(25U + (50U * darkness) / 4095U);
    }
    return backlight_set_percent(&backlight, percent);
}

static void inspection_led(inspection_led_t led)
{
    platform_leds_set(led == INS_LED_PASS, led == INS_LED_BUSY,
                      led == INS_LED_REJECT || led == INS_LED_FAULT || storage_state != STORAGE_OK);
}

static inspection_result_t store_result(storage_result_t result)
{
    if (result == STORAGE_BUSY) { return INS_BUSY; }
    if (result == STORAGE_OK) { return INS_OK; }
    if (result == STORAGE_IO || result == STORAGE_NO_SPACE || result == STORAGE_CORRUPT ||
        result == STORAGE_READ_ONLY || result == STORAGE_NOT_MOUNTED)
    {
        storage_state = result;
    }
    return INS_IO;
}

static inspection_result_t store_inspection(const inspection_record_t *record,
                                             const inspection_frame_t *frame)
{
    if (frame != NULL && record->outcome == INS_REJECT)
    {
        const storage_rgb565_frame_t defect = {
            .pixels = frame->pixels, .bytes = frame->bytes, .sequence = frame->sequence,
            .captured_ms = frame->captured_ms, .width = frame->width, .height = frame->height,
            .stride = frame->stride,
        };
        storage_result_t status = storage_save_defect(&defect);
        if (status != STORAGE_OK) { return store_result(status); }
    }

    const inspection_prediction_t *prediction = &record->prediction;
    const storage_sort_record_t row = {
        .sequence = record->sequence, .trigger_ms = record->trigger_ms,
        .completed_ms = record->completed_ms,
        .marker_class_id = prediction->valid && prediction->marker_class < 16U ?
                           prediction->marker_class : STORAGE_MARKER_UNKNOWN,
        .outcome = record->outcome == INS_PASS ? STORAGE_SORT_PASS :
                   record->outcome == INS_REJECT ? STORAGE_SORT_REJECT : STORAGE_SORT_ERROR,
        .peak_score = prediction->valid ? prediction->peak_score : 0,
        .score_scale = prediction->valid ? prediction->score_scale : 0U,
        .error_name = record->error == INS_ERR_NONE ? NULL : inspection_error_name(record->error),
    };
    return store_result(storage_append_sort(&row));
}

static const inspection_io_t inspection_io = {
    .light = inspection_light,
    .gate = set_gate,
    .store = store_inspection,
    .indicate = inspection_led,
};

bool app_init(void)
{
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

    if (!servo_set_angle(&servo, 90U))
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

    const bool uart_ok = platform_uart_start();
    const bool servo_ok = platform_servo_start();

    printf("\r\n============================================================\r\n");
    printf("                 VerifEye - STARTUP SELF-TEST                \r\n");
    printf("============================================================\r\n");
    printf(" Camera    | status=%-5s id=0x%04X check=chip_id\r\n",
           camera_ok ? "OK" : "ERROR", (unsigned int)cam_id);
    printf(" Flash     | status=%-5s id=0x%06lX check=chip_id\r\n",
           flash_ok ? "OK" : "ERROR", (unsigned long)flash_id);
    printf(" LittleFS  | status=%s check=mount_and_directories\r\n",
           storage_result_text(storage_state));
    printf(" USART2    | status=%-5s check=rx_start baud=115200\r\n",
           uart_ok ? "OK" : "ERROR");
    printf(" Servo     | status=%-5s check=pwm_start target_deg=90\r\n",
           servo_ok ? "OK" : "ERROR");
    printf("------------------------------------------------------------\r\n");
    printf(" Bring-up  | status=%s\r\n",
           camera_ok && flash_ok && storage_ok && uart_ok && servo_ok
               ? "OK" : "ERROR");
    printf("============================================================\r\n\r\n");

    fflush(stdout);

    char startup[160];
    (void)snprintf(startup, sizeof(startup),
                   "STAT startup camera=%s flash=%s littlefs=%s servo=%s result=%s\r\n",
                   camera_ok ? "OK" : "ERROR", flash_ok ? "OK" : "ERROR",
                   storage_result_text(storage_state), servo_ok ? "OK" : "ERROR",
                   camera_ok && flash_ok && storage_ok && uart_ok && servo_ok ? "OK" : "DEGRADED");
    const bool report_ok = platform_uart_log_write_bytes(startup, strlen(startup));
    if (!report_ok) {
        printf("[USART3 TX] status=ERROR check=startup_report\r\n");
        fflush(stdout);
    }

    platform_button_event_t trigger, mode;
    platform_buttons_init(&trigger, &mode);
    button_init(&trigger_button, trigger.pressed, trigger.changed_at_ms, 30U);
    button_init(&mode_button, mode.pressed, mode.changed_at_ms, 30U);

    calibration_light = false;
    beam_light_settling = false;
    sensor_sampled = false;
    sensor_ok = false;
    sensor_raw = 0U;
    mode_stop = mode.pressed;
    mode_pressed_ms = mode.changed_at_ms;
    const bool inspection_ok = inspection_init(&inspection, &inspection_config,
                                               &inspection_services, &inspection_io);
    if (inspection_ok)
    {
        console_init(&storage_state, &inspection, console_flash_ready, set_gate, set_calibration_light);
    }
    return servo_ok && uart_ok && report_ok && inspection_ok;
}

void app_process(uint32_t now_ms)
{
    if (beam_light_settling && (uint32_t)(now_ms - beam_light_started_ms) >= BEAM_LIGHT_SETTLE_MS)
    {
        beam_light_settling = false;
        select_beam_thresholds(true);
    }
    if (!sensor_sampled || (uint32_t)(now_ms - last_adc_ms) >= 2U)
    {
        uint16_t voltage_mv;
        sensor_ok = photoresistor_read(&photoresistor, &sensor_raw, &voltage_mv) && sensor_raw <= 4095U;
        sensor_sampled = true;
        last_adc_ms = now_ms;
    }

    platform_button_event_t trigger, mode;
    platform_buttons_take_events(&trigger, &mode);
    if (trigger.changed) { button_on_edge(&trigger_button, trigger.pressed, trigger.changed_at_ms); }
    if (mode.changed) { button_on_edge(&mode_button, mode.pressed, mode.changed_at_ms); }

    const bool trigger_pressed = button_process(&trigger_button, now_ms);
    const bool mode_was_pressed = mode_button.stable;
    const bool mode_pressed = button_process(&mode_button, now_ms);
    if (mode_pressed)
    {
        mode_pressed_ms = now_ms;
        mode_stop = inspection_active(&inspection);
    }
    if (mode_button.stable && (uint32_t)(now_ms - mode_pressed_ms) >= 800U) { mode_stop = true; }

    const bool mode_released = mode_was_pressed && !mode_button.stable;
    const bool mode_requested = mode_released && !mode_stop && inspection.state == INS_IDLE;
    const bool toggle_mode = mode_requested && sensor_ok && prepare_mode_switch(now_ms);
    if (calibration_light && (trigger_pressed || mode_stop || !sensor_ok))
    {
        (void)set_calibration_light(0U);
    }
    const inspection_input_t input = {
        .sensor_ok = sensor_ok,
        .storage_ready = storage_state == STORAGE_OK && !platform_storage_read_only(),
        .console_busy = console_busy(),
        .trigger = trigger_pressed && !calibration_light,
        .acknowledge = trigger_pressed,
        .toggle_mode = toggle_mode,
        .stop = mode_button.stable && mode_stop,
        .sensor_raw = sensor_raw,
    };
    if (mode_released) { mode_stop = false; }

    const inspection_error_t previous_error = inspection.error;
    const bool previous_mode = inspection.automatic;
    inspection_process(&inspection, &input, now_ms);
    if (inspection.error != previous_error || inspection.automatic != previous_mode)
    {
        printf("[INSPECTION] state=%s mode=%s error=%s\r\n", inspection_state_name(inspection.state),
               inspection.automatic ? "AUTO" : "MANUAL", inspection_error_name(inspection.error));
        fflush(stdout);
    }

    storage_result_t previous_storage = storage_state;
    console_process();
    if (inspection.state == INS_IDLE && previous_storage != storage_state) { inspection_led(INS_LED_IDLE); }
}
