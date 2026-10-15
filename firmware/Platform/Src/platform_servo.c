#include "platform_servo.h"
#include "tim.h"

bool platform_servo_start(void)
{
    platform_servo_set_pulse_us(1500U);

    return HAL_TIM_PWM_Start(&htim3, TIM_CHANNEL_1) == HAL_OK;
}

void platform_servo_set_pulse_us(uint16_t pulse_us)
{
    __HAL_TIM_SET_COMPARE(&htim3, TIM_CHANNEL_1, pulse_us);
}