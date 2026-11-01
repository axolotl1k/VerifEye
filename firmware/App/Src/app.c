#include "app.h"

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
#define FLASH_TEST_SECTOR_ADDR   (0x7F0000U)

static servo_t servo;
static photoresistor_t photoresistor;
static backlight_t backlight;
static w25q64_t flash;
static ov5640_t camera;

static button_t trigger_button;
static button_t mode_button;

static bool flash_run_self_test(uint32_t *out_id)
{
    uint32_t id = 0U;
    const bool id_read = w25q64_read_id(&flash, &id);

    if (out_id != NULL)
    {
        *out_id = id;
    }

    if (!id_read || id != W25Q64_EXPECTED_JEDEC_ID)
    {
        return false;
    }

    if (!w25q64_erase_sector(&flash, FLASH_TEST_SECTOR_ADDR))
    {
        return false;
    }

    const uint8_t pattern_tx[] = {
        0xDEU, 0xADU, 0xBEU, 0xEFU,
        0x01U, 0x02U, 0x03U, 0x04U
    };

    uint8_t pattern_rx[sizeof(pattern_tx)] = {0};

    if (!w25q64_program_page(&flash,
                             FLASH_TEST_SECTOR_ADDR,
                             pattern_tx,
                             sizeof(pattern_tx)))
    {
        return false;
    }

    if (!w25q64_read(&flash,
                     FLASH_TEST_SECTOR_ADDR,
                     pattern_rx,
                     sizeof(pattern_rx)))
    {
        return false;
    }

    return memcmp(pattern_tx, pattern_rx, sizeof(pattern_tx)) == 0;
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

    const bool uart_ok = platform_uart_start();
    const bool servo_ok = platform_servo_start();

    printf("\r\n============================================================\r\n");
    printf("                 VerifEye - STARTUP SELF-TEST                \r\n");
    printf("============================================================\r\n");
    printf(" Camera    | status=%-5s id=0x%04X check=chip_id\r\n",
           camera_ok ? "OK" : "ERROR", (unsigned int)cam_id);
    printf(" Flash     | status=%-5s id=0x%06lX check=write_read\r\n",
           flash_ok ? "OK" : "ERROR", (unsigned long)flash_id);
    printf(" UART2     | status=%-5s check=rx_start baud=115200\r\n",
           uart_ok ? "OK" : "ERROR");
    printf(" Servo     | status=%-5s check=pwm_start target_deg=90\r\n",
           servo_ok ? "OK" : "ERROR");
    printf("------------------------------------------------------------\r\n");
    printf(" Bring-up  | status=%s\r\n",
           camera_ok && flash_ok && uart_ok && servo_ok
               ? "OK" : "ERROR");
    printf("============================================================\r\n\r\n");

    fflush(stdout);

    platform_button_event_t trigger, mode;
    platform_buttons_init(&trigger, &mode);
    button_init(&trigger_button, trigger.pressed, trigger.changed_at_ms, 30U);
    button_init(&mode_button, mode.pressed, mode.changed_at_ms, 30U);

    return servo_ok;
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

    char line[PLATFORM_UART_LINE_CAPACITY];

    if (platform_uart_read_line(line, sizeof(line)))
    {
        printf("\r\n[UART2 RX] %s\r\n", line);
        fflush(stdout);

        bool echo_ok = platform_uart_write("STM32 Received: ");

        if (echo_ok)
        {
            echo_ok = platform_uart_write(line);
        }

        if (echo_ok)
        {
            echo_ok = platform_uart_write("\r\n");
        }

        if (!echo_ok)
        {
            printf("[UART2 TX] status=ERROR check=echo_tx\r\n");
            fflush(stdout);
        }
    }

    if ((uint32_t)(now_ms - last_status_block_ms) >= 2000U)
    {
        last_status_block_ms = now_ms;

        servo_high = !servo_high;
        const uint16_t angle = servo_high ? 45U : 135U;
        const bool servo_ok = servo_set_angle(&servo, angle);

        platform_leds_set(led_step == 0U,
                          led_step == 1U,
                          led_step == 2U);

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