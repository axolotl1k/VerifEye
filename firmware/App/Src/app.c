#include "app.h"

#include "servo.h"
#include "photoresistor.h"
#include "button.h"
#include "backlight.h"

#include "platform_servo.h"
#include "platform_adc.h"
#include "platform_buttons.h"
#include "platform_leds.h"
#include "platform_backlight.h"

#include "main.h"
#include "i2c.h"

#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>

#define OV5640_SCCB_ADDR_7BIT      (0x3CU)
#define OV5640_I2C_ADDR_HAL        (OV5640_SCCB_ADDR_7BIT << 1)
#define OV5640_CHIP_ID             (0x5640U)
#define OV5640_REG_CHIP_ID_HIGH    (0x300AU)
#define OV5640_REG_CHIP_ID_LOW     (0x300BU)

static servo_t servo;
static photoresistor_t photoresistor;
static backlight_t backlight;

static button_t trigger_button;
static button_t mode_button;
static bool buttons_initialized;

static bool camera_online;

static void camera_hw_powerup(void)
{
    HAL_GPIO_WritePin(GPIOC, GPIO_PIN_11, GPIO_PIN_RESET);
    HAL_Delay(10);

    HAL_GPIO_WritePin(GPIOC, GPIO_PIN_10, GPIO_PIN_RESET);
    HAL_Delay(20);
    HAL_GPIO_WritePin(GPIOC, GPIO_PIN_10, GPIO_PIN_SET);
    HAL_Delay(30);
}

static bool camera_read_chip_id(uint16_t *out_id)
{
    if (!out_id) return false;

    uint8_t high = 0;
    uint8_t low = 0;

    if (HAL_I2C_Mem_Read(&hi2c1, OV5640_I2C_ADDR_HAL, OV5640_REG_CHIP_ID_HIGH,
                         I2C_MEMADD_SIZE_16BIT, &high, 1, 100) != HAL_OK) {
        return false;
    }

    if (HAL_I2C_Mem_Read(&hi2c1, OV5640_I2C_ADDR_HAL, OV5640_REG_CHIP_ID_LOW,
                         I2C_MEMADD_SIZE_16BIT, &low, 1, 100) != HAL_OK) {
        return false;
    }

    *out_id = ((uint16_t)high << 8) | low;
    return true;
}

bool app_init(void)
{
    if (!servo_init(&servo, platform_servo_set_pulse_us)) return false;
    if (!photoresistor_init(&photoresistor, platform_adc_read_raw, 3300U)) return false;
    if (!backlight_init(&backlight, platform_backlight_set_pulse_ticks, platform_backlight_get_period_ticks())) return false;
    if (!backlight_set_percent(&backlight, 25U)) return false;
    if (!platform_backlight_start()) return false;
    if (!servo_set_angle(&servo, 90U)) return false;

    platform_leds_set(false, false, false);

    camera_hw_powerup();
    uint16_t cam_id = 0;
    camera_online = (camera_read_chip_id(&cam_id) && (cam_id == OV5640_CHIP_ID));

    printf("\r\n=== CAMERA BRINGUP ===\r\n");
    printf(" [I2C1] Camera OV5640: %s (ID: 0x%04X)\r\n", camera_online ? "READY" : "ERROR", cam_id);
    printf("======================\r\n\r\n");
    fflush(stdout);

    return platform_servo_start();
}

void app_process(uint32_t now_ms)
{
    static uint32_t last_status_block_ms;
    static uint8_t led_step;
    static bool backlight_high;

    const bool trigger_pressed = platform_trigger_is_pressed();
    const bool mode_pressed = platform_mode_is_pressed();

    if (!buttons_initialized)
    {
        button_init(&trigger_button, trigger_pressed, now_ms, 30U);
        button_init(&mode_button, mode_pressed, now_ms, 30U);
        buttons_initialized = true;
    }
    else
    {
        if (button_update(&trigger_button, trigger_pressed, now_ms))
        {
            printf("\r\n[EVENT] Button Trigger PRESSED\r\n");
            fflush(stdout);
        }

        if (button_update(&mode_button, mode_pressed, now_ms))
        {
            printf("\r\n[EVENT] Button Mode PRESSED\r\n");
            fflush(stdout);
        }
    }

    if ((uint32_t)(now_ms - last_status_block_ms) >= 2000U)
    {
        last_status_block_ms = now_ms;

        platform_leds_set(led_step == 0U, led_step == 1U, led_step == 2U);

        backlight_high = !backlight_high;
        backlight_set_percent(&backlight, backlight_high ? 75U : 25U);

        uint16_t photo_raw = 0;
        uint16_t photo_mv = 0;
        photoresistor_read(&photoresistor, &photo_raw, &photo_mv);

        uint16_t cam_id = 0;
        bool cam_ok = camera_read_chip_id(&cam_id);

        printf("[T=%lu ms] Camera: %s (ID: 0x%04X) | Light: %u mV\r\n",
               (unsigned long)now_ms, cam_ok ? "OK" : "ERR", cam_id, photo_mv);
        fflush(stdout);

        led_step = (uint8_t)((led_step + 1U) % 4U);
    }
}
