#include "platform_leds.h"
#include "main.h"

void platform_leds_set(bool pass, bool busy, bool alarm)
{
    HAL_GPIO_WritePin(LED_PASS_GPIO_Port, LED_PASS_Pin,
                      pass ? GPIO_PIN_SET : GPIO_PIN_RESET);

    HAL_GPIO_WritePin(LED_BUSY_GPIO_Port, LED_BUSY_Pin,
                      busy ? GPIO_PIN_SET : GPIO_PIN_RESET);

    HAL_GPIO_WritePin(LED_ALARM_GPIO_Port, LED_ALARM_Pin,
                      alarm ? GPIO_PIN_SET : GPIO_PIN_RESET);
}