#include "button.h"

void button_init(button_t *button, bool pressed,
                 uint32_t now_ms, uint32_t debounce_ms)
{
    button->candidate = pressed;
    button->stable = pressed;
    button->changed_at_ms = now_ms;
    button->debounce_ms = debounce_ms;
}

void button_on_edge(button_t *button, bool pressed, uint32_t edge_ms)
{
    button->candidate = pressed;
    button->changed_at_ms = edge_ms;
}

bool button_process(button_t *button, uint32_t now_ms)
{
    const uint32_t elapsed = now_ms - button->changed_at_ms;
    /* An IRQ may be newer than the app_process() timestamp. Wait for next call. */
    if (button->candidate != button->stable &&
        elapsed <= INT32_MAX && elapsed >= button->debounce_ms)
    {
        button->stable = button->candidate;
        return button->stable;
    }
    return false;
}

bool button_update(button_t *button, bool pressed, uint32_t now_ms)
{
    if (pressed != button->candidate)
    {
        button_on_edge(button, pressed, now_ms);
    }
    return button_process(button, now_ms);
}
