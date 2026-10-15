#include "app.h"
#include "servo.h"
#include "platform_servo.h"
#include "photoresistor.h"
#include "platform_adc.h"

#include <stdio.h>

static servo_t servo;
static photoresistor_t photoresistor;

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

    if (!servo_set_angle(&servo, 90U))
    {
        return false;
    }

    return platform_servo_start();
}

void app_process(void)
{
    uint16_t raw;
    uint16_t voltage_mv;

    if (photoresistor_read(&photoresistor, &raw, &voltage_mv))
    {
        printf("device=photoresistor status=OK raw=%u voltage_mv=%u\r\n",
               (unsigned int)raw,
               (unsigned int)voltage_mv);
    }
    else
    {
        printf("device=photoresistor status=ERROR\r\n");
    }

    fflush(stdout);
}