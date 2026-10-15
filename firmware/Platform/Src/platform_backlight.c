#include "platform_backlight.h"
#include "tim.h"

bool platform_backlight_start(void)
{
    return HAL_TIM_PWM_Start(&htim4, TIM_CHANNEL_1) == HAL_OK;
}

uint32_t platform_backlight_get_period_ticks(void)
{
    return __HAL_TIM_GET_AUTORELOAD(&htim4) + 1U;
}

void platform_backlight_set_pulse_ticks(uint32_t pulse_ticks)
{
    __HAL_TIM_SET_COMPARE(&htim4, TIM_CHANNEL_1, pulse_ticks);
}