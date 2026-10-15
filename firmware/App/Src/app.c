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

#include <stdio.h>

static servo_t servo;
static photoresistor_t photoresistor;
static backlight_t backlight;

static button_t trigger_button;
static button_t mode_button;
static bool buttons_initialized;

bool app_init(void)
{
    if (!servo_init(&servo, platform_servo_set_pulse_us))
    {
        return false;
    }

    if (!photoresistor_init(&photoresistor, platform_adc_read_raw, 3300U))
    {
        return false;
    }

    if (!backlight_init(
            &backlight,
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

    return platform_servo_start();
}

void app_process(uint32_t now_ms)
{
    static uint32_t last_photo_ms;
    static uint32_t last_led_ms;
    static uint32_t last_backlight_ms;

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
            printf("device=button name=trigger event=pressed\r\n");
            fflush(stdout);
        }

        if (button_update(&mode_button, mode_pressed, now_ms))
        {
            printf("device=button name=mode event=pressed\r\n");
            fflush(stdout);
        }
    }

    if ((uint32_t)(now_ms - last_photo_ms) >= 200U)
    {
        last_photo_ms = now_ms;

        uint16_t raw;
        uint16_t voltage_mv;

        if (photoresistor_read(&photoresistor, &raw, &voltage_mv))
        {
            printf(
                "device=photoresistor status=OK raw=%u voltage_mv=%u\r\n",
                (unsigned int)raw,
                (unsigned int)voltage_mv
            );
        }
        else
        {
            printf("device=photoresistor status=ERROR\r\n");
        }

        fflush(stdout);
    }

    if ((uint32_t)(now_ms - last_led_ms) >= 1000U)
    {
        last_led_ms = now_ms;

        platform_leds_set(led_step == 0U,
                          led_step == 1U,
                          led_step == 2U);

        printf("device=led test_step=%u\r\n", (unsigned int)led_step);
        fflush(stdout);

        led_step = (uint8_t)((led_step + 1U) % 4U);
    }

    if ((uint32_t)(now_ms - last_backlight_ms) >= 2000U)
    {
        last_backlight_ms = now_ms;
        backlight_high = !backlight_high;

        const uint8_t percent = backlight_high ? 75U : 25U;

        if (backlight_set_percent(&backlight, percent))
        {
            printf("device=backlight status=OK duty_percent=%u\r\n",
                   (unsigned int)percent);
        }
        else
        {
            printf("device=backlight status=ERROR\r\n");
        }

        fflush(stdout);
    }
}