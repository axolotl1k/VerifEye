#ifndef PLATFORM_BUTTONS_H
#define PLATFORM_BUTTONS_H

#include <stdbool.h>
#include <stdint.h>

typedef struct
{
    bool changed;
    bool pressed;
    uint32_t changed_at_ms;
} platform_button_event_t;

/* Initial levels are captured once; subsequent changes come from EXTI. */
void platform_buttons_init(platform_button_event_t *trigger,
                           platform_button_event_t *mode);
void platform_buttons_take_events(platform_button_event_t *trigger,
                                  platform_button_event_t *mode);

#endif
