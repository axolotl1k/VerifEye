#ifndef BACKLIGHT_H
#define BACKLIGHT_H

#include <stdbool.h>
#include <stdint.h>

typedef void (*backlight_set_pulse_fn)(uint32_t pulse_ticks);

typedef struct
{
    backlight_set_pulse_fn set_pulse;
    uint32_t period_ticks;
} backlight_t;

bool backlight_init(backlight_t *light,
                    backlight_set_pulse_fn set_pulse,
                    uint32_t period_ticks);

bool backlight_set_percent(backlight_t *light, uint8_t percent);

#endif