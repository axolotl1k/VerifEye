#ifndef PLATFORM_LEDS_H
#define PLATFORM_LEDS_H

#include <stdbool.h>

void platform_leds_set(bool pass, bool busy, bool alarm);

#endif