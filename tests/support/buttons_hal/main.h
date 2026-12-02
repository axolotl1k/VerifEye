#ifndef BUTTONS_TEST_HAL_H
#define BUTTONS_TEST_HAL_H
#include <stdint.h>
typedef struct { uint32_t unused; } GPIO_TypeDef;
typedef enum { GPIO_PIN_RESET, GPIO_PIN_SET } GPIO_PinState;
extern GPIO_TypeDef test_gpio;
#define BTN_TRIG_Pin ((uint16_t)(1U << 13))
#define BTN_MODE_Pin ((uint16_t)(1U << 14))
#define BTN_TRIG_GPIO_Port (&test_gpio)
#define BTN_MODE_GPIO_Port (&test_gpio)
#define MOTOR_EN_Pin ((uint16_t)(1U << 2))
#define MOTOR_EN_GPIO_Port (&test_gpio)
uint32_t __get_PRIMASK(void);
void __disable_irq(void);
void __set_PRIMASK(uint32_t value);
GPIO_PinState HAL_GPIO_ReadPin(GPIO_TypeDef *port, uint16_t pin);
void HAL_GPIO_WritePin(GPIO_TypeDef *port, uint16_t pin, GPIO_PinState state);
uint32_t HAL_GetTick(void);
void HAL_GPIO_EXTI_Callback(uint16_t pin);
#endif
