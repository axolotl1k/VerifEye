#include "backlight.h"

#include <stddef.h>

bool backlight_init(backlight_t *light,
                    backlight_set_pulse_fn set_pulse,
                    uint32_t period_ticks)
{
    /*
     * Обмеження відповідає 16-бітному таймеру.
     * Значення CCR для 100% також має вміщатися в 16 біт.
     */
    if (light == NULL || set_pulse == NULL ||
        period_ticks == 0U || period_ticks > 65535U)
    {
        return false;
    }

    light->set_pulse = set_pulse;
    light->period_ticks = period_ticks;
    light->set_pulse(0U);

    return true;
}

bool backlight_set_percent(backlight_t *light, uint8_t percent)
{
    if (light == NULL || light->set_pulse == NULL ||
        light->period_ticks == 0U ||
        light->period_ticks > 65535U || percent > 100U)
    {
        return false;
    }

    const uint32_t pulse_ticks =
        (light->period_ticks * percent + 50U) / 100U;

    light->set_pulse(pulse_ticks);

    return true;
}