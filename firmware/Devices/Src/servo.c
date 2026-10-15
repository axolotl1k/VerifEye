#include "servo.h"

#include <stddef.h>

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
    if (servo == NULL || servo->set_pulse == NULL || angle_deg > 180U)
    {
        return false;
    }

    const uint16_t pulse_us =
        (uint16_t)(1000U + ((uint32_t)angle_deg * 1000U + 90U) / 180U);

    servo->set_pulse(pulse_us);

    return true;
}