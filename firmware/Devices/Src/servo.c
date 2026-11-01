#include "servo.h"

#include <stddef.h>

#define SERVO_MIN_PULSE_US 500U
#define SERVO_MAX_PULSE_US 2500U
#define SERVO_ANGLE_SCALE  180U

#define SERVO_MIN_ANGLE_DEG 45U
#define SERVO_MAX_ANGLE_DEG 135U

bool servo_init(servo_t *servo, servo_set_pulse_fn set_pulse)
{
    if (servo == NULL || set_pulse == NULL)
    {
        return false;
    }

    servo->set_pulse = set_pulse;

    return true;
}

bool servo_set_angle(servo_t *servo, uint16_t angle_deg)
{
    if (servo == NULL ||
        servo->set_pulse == NULL ||
        angle_deg < SERVO_MIN_ANGLE_DEG ||
        angle_deg > SERVO_MAX_ANGLE_DEG)
    {
        return false;
    }

    const uint32_t span_us =
        SERVO_MAX_PULSE_US - SERVO_MIN_PULSE_US;

    const uint16_t pulse_us = (uint16_t)(
        SERVO_MIN_PULSE_US +
        ((uint32_t)angle_deg * span_us + SERVO_ANGLE_SCALE / 2U)
        / SERVO_ANGLE_SCALE
    );

    servo->set_pulse(pulse_us);

    return true;
}