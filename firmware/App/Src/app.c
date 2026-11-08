#include "app.h"
#include "console.h"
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

static servo_t servo;
static photoresistor_t photoresistor;
static backlight_t backlight;
static w25q64_t flash;
static ov5640_t camera;

static button_t trigger_button;
static button_t mode_button;
static storage_result_t storage_state;
static uint16_t manual_gate_angle;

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

static bool console_set_gate(uint16_t angle)
{
    if (!servo_set_angle(&servo, angle)) { return false; }
    manual_gate_angle = angle;
    return true;
}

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

    if (!backlight_set_percent(&backlight, 25U))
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

    manual_gate_angle = 0U;
    console_init(&storage_state, console_flash_ready, console_set_gate);
    return servo_ok && uart_ok && report_ok;
}

void app_process(uint32_t now_ms)
{
    static uint32_t last_status_block_ms;
    static uint8_t led_step;
    static bool backlight_high;
    static bool servo_high;

    platform_button_event_t trigger, mode;
    platform_buttons_take_events(&trigger, &mode);
    if (trigger.changed)
    {
        button_on_edge(&trigger_button, trigger.pressed, trigger.changed_at_ms);
    }
    if (mode.changed)
    {
        button_on_edge(&mode_button, mode.pressed, mode.changed_at_ms);
    }
    if (button_process(&trigger_button, now_ms))
    {
        printf("\r\n[BUTTON] name=trigger event=pressed\r\n");
        fflush(stdout);
    }
    if (button_process(&mode_button, now_ms))
    {
        printf("\r\n[BUTTON] name=mode event=pressed\r\n");
        fflush(stdout);
    }

    console_process();

    if ((uint32_t)(now_ms - last_status_block_ms) >= 2000U)
    {
        last_status_block_ms = now_ms;

        servo_high = storage_state == STORAGE_OK && !servo_high;
        const uint16_t angle = manual_gate_angle != 0U ? manual_gate_angle : (servo_high ? 45U : 135U);
        const bool servo_ok = storage_state == STORAGE_OK &&
                              (manual_gate_angle != 0U || servo_set_angle(&servo, angle));

        platform_leds_set(storage_state == STORAGE_OK && led_step == 0U,
                          storage_state == STORAGE_OK && led_step == 1U,
                          storage_state != STORAGE_OK || led_step == 2U);

        backlight_high = !backlight_high;
        const uint8_t percent = backlight_high ? 75U : 25U;

        const bool backlight_ok =
            backlight_set_percent(&backlight, percent);

        uint16_t photo_raw = 0U;
        uint16_t photo_mv = 0U;

        const bool photo_ok =
            photoresistor_read(&photoresistor, &photo_raw, &photo_mv);

        uint16_t cam_id = 0U;
        const bool camera_ok = ov5640_read_id(&camera, &cam_id) &&
                               cam_id == OV5640_CHIP_ID;

        uint32_t flash_id = 0U;
        const bool flash_ok = w25q64_read_id(&flash, &flash_id) &&
                              flash_id == W25Q64_EXPECTED_JEDEC_ID;

        static const char *const led_names[] = {
            "PASS", "BUSY", "ALARM", "ALL_OFF"
        };

        printf("\r\n=== SYSTEM STATUS | time_ms=%lu ===\r\n",
               (unsigned long)now_ms);
        printf(" Camera    | status=%-5s id=0x%04X check=chip_id\r\n",
               camera_ok ? "OK" : "ERROR", (unsigned int)cam_id);
        printf(" Flash     | status=%-5s id=0x%06lX check=chip_id\r\n",
               flash_ok ? "OK" : "ERROR", (unsigned long)flash_id);
        printf(" LittleFS  | status=%s\r\n", storage_result_text(storage_state));

        if (photo_ok)
        {
            printf(" Photo ADC | status=OK    raw=%u voltage_mv=%u\r\n",
                   (unsigned int)photo_raw, (unsigned int)photo_mv);
        }
        else
        {
            printf(" Photo ADC | status=ERROR raw=NA voltage_mv=NA\r\n");
        }

        printf(" Backlight | status=%-5s duty_percent=%u\r\n",
               backlight_ok ? "OK" : "ERROR", (unsigned int)percent);
        printf(" Servo     | status=%-5s target_deg=%u check=command_only\r\n",
               servo_ok ? "OK" : "ERROR", (unsigned int)angle);
        printf(" LED       | step=%u output=%s\r\n",
               (unsigned int)led_step, led_names[led_step]);
        printf("============================================================\r\n");

        fflush(stdout);

        led_step = (uint8_t)((led_step + 1U) % 4U);
    }
}
