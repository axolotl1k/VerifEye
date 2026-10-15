#ifndef PLATFORM_SERVO_H
#define PLATFORM_SERVO_H

#include <stdbool.h>
#include <stdint.h>

bool platform_servo_start(void);
void platform_servo_set_pulse_us(uint16_t pulse_us);

#endif