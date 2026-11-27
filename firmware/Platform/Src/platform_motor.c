#include "platform_motor.h"
#include "main.h"

void platform_motor_set_enabled(bool enabled)
{
    HAL_GPIO_WritePin(MOTOR_EN_GPIO_Port, MOTOR_EN_Pin,
                      enabled ? GPIO_PIN_SET : GPIO_PIN_RESET);
}
