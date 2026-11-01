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

/* Every captured edge restarts the quiet interval, including coalesced bounce. */
void button_on_edge(button_t *button, bool pressed, uint32_t edge_ms);
bool button_process(button_t *button, uint32_t now_ms);
bool button_update(button_t *button, bool pressed, uint32_t now_ms);

#endif