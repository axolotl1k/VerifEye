#ifndef PLATFORM_BACKLIGHT_H
#define PLATFORM_BACKLIGHT_H

#include <stdbool.h>
#include <stdint.h>

bool platform_backlight_start(void);
uint32_t platform_backlight_get_period_ticks(void);
void platform_backlight_set_pulse_ticks(uint32_t pulse_ticks);

#endif