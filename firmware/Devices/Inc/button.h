#ifndef BUTTON_H
#define BUTTON_H

#include <stdbool.h>
#include <stdint.h>

typedef struct
{
    bool candidate;
    bool stable;
    uint32_t changed_at_ms;
    uint32_t debounce_ms;
} button_t;

void button_init(button_t *button, bool pressed,
                 uint32_t now_ms, uint32_t debounce_ms);

bool button_update(button_t *button, bool pressed, uint32_t now_ms);

#endif