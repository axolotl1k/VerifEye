#include "platform_buttons.h"
#include "main.h"

static volatile platform_button_event_t trigger_event;
static volatile platform_button_event_t mode_event;
static volatile bool initialized;

static void capture(volatile platform_button_event_t *event,
                    GPIO_TypeDef *port, uint16_t pin)
{
    event->pressed = HAL_GPIO_ReadPin(port, pin) == GPIO_PIN_RESET;
    event->changed_at_ms = HAL_GetTick();
    event->changed = true;
}

void platform_buttons_init(platform_button_event_t *trigger,
                           platform_button_event_t *mode)
{
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    capture(&trigger_event, BTN_TRIG_GPIO_Port, BTN_TRIG_Pin);
    capture(&mode_event, BTN_MODE_GPIO_Port, BTN_MODE_Pin);
    trigger_event.changed = false;
    mode_event.changed = false;
    *trigger = trigger_event;
    *mode = mode_event;
    initialized = true;
    __set_PRIMASK(primask);
}

void HAL_GPIO_EXTI_Callback(uint16_t pin)
{
    if (!initialized)
    {
        return;
    }

    if (pin == BTN_TRIG_Pin)
    {
        capture(&trigger_event, BTN_TRIG_GPIO_Port, BTN_TRIG_Pin);
    }
    else if (pin == BTN_MODE_Pin)
    {
        capture(&mode_event, BTN_MODE_GPIO_Port, BTN_MODE_Pin);
    }
}

void platform_buttons_take_events(platform_button_event_t *trigger,
                                  platform_button_event_t *mode)
{
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    *trigger = trigger_event;
    *mode = mode_event;
    trigger_event.changed = false;
    mode_event.changed = false;
    __set_PRIMASK(primask);
}
