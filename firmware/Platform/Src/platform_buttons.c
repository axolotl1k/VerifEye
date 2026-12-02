#include "platform_buttons.h"
#include "platform_perf.h"
#include "main.h"

#include <stddef.h>

static volatile platform_button_event_t trigger_event;
static volatile platform_button_event_t mode_event;
static volatile bool initialized;
static void (*volatile mode_wakeup)(void);

static void capture(volatile platform_button_event_t *event,
                    GPIO_TypeDef *port, uint16_t pin)
{
    const bool pressed = HAL_GPIO_ReadPin(port, pin) == GPIO_PIN_RESET;
    const uint32_t now = HAL_GetTick();
    if (!pressed && event->pressed && now - event->changed_at_ms >= PLATFORM_BUTTON_DEBOUNCE_MS)
    {
        event->completed_press = true;
        event->completed_press_at_ms = event->changed_at_ms;
        event->completed_press_at_cycles = event->changed_at_cycles;
    }
    event->pressed = pressed;
    event->changed_at_ms = now;
    event->changed_at_cycles = platform_perf_cycles();
    event->changed = true;
}

void platform_buttons_init(platform_button_event_t *trigger,
                           platform_button_event_t *mode)
{
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    trigger_event = (platform_button_event_t){0};
    mode_event = (platform_button_event_t){0};
    mode_wakeup = NULL;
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
        void (*wakeup)(void) = mode_wakeup;
        if (wakeup != NULL) { wakeup(); }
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
    trigger_event.completed_press = false;
    mode_event.completed_press = false;
    __set_PRIMASK(primask);
}

platform_button_event_t platform_buttons_peek_mode(void)
{
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    const platform_button_event_t event = mode_event;
    __set_PRIMASK(primask);
    return event;
}

void platform_buttons_set_mode_wakeup(void (*wakeup)(void))
{
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    mode_wakeup = wakeup;
    __set_PRIMASK(primask);
}
