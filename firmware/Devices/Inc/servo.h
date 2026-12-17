#ifndef SERVO_H
#define SERVO_H

#include <stdbool.h>
#include <stdint.h>

#define SERVO_MIN_ANGLE_DEG 0U
#define SERVO_MAX_ANGLE_DEG 135U

typedef void (*servo_set_pulse_fn)(uint16_t pulse_us);

typedef struct
{
    servo_set_pulse_fn set_pulse;
} servo_t;

bool servo_init(servo_t *servo, servo_set_pulse_fn set_pulse);
bool servo_set_angle(servo_t *servo, uint16_t angle_deg);

#endif