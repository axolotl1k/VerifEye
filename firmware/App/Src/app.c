#include "app.h"
#include "servo.h"
#include "platform_servo.h"

static servo_t servo;

bool app_init(void)
{
    if (!servo_init(&servo, platform_servo_set_pulse_us))
    {
        return false;
    }

    if (!servo_set_angle(&servo, 90U))
    {
        return false;
    }

    return platform_servo_start();
}