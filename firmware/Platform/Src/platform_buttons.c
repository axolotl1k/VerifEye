#include "platform_buttons.h"
#include "main.h"

bool platform_trigger_is_pressed(void)
{
    return HAL_GPIO_ReadPin(BTN_TRIG_GPIO_Port, BTN_TRIG_Pin)
           == GPIO_PIN_RESET;
}

bool platform_mode_is_pressed(void)
{
    return HAL_GPIO_ReadPin(BTN_MODE_GPIO_Port, BTN_MODE_Pin)
           == GPIO_PIN_RESET;
}