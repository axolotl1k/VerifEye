#include "button.h"

void button_init(button_t *button, bool pressed,
                 uint32_t now_ms, uint32_t debounce_ms)
{
    button->candidate = pressed;
    button->stable = pressed;
    button->changed_at_ms = now_ms;
    button->debounce_ms = debounce_ms;
}

bool button_update(button_t *button, bool pressed, uint32_t now_ms)
{
    if (pressed != button->candidate)
    {
        button->candidate = pressed;
        button->changed_at_ms = now_ms;
    }

    if (button->candidate != button->stable &&
        (uint32_t)(now_ms - button->changed_at_ms) >= button->debounce_ms)
    {
        button->stable = button->candidate;

        /* Подія лише при натисканні, без повторів при утриманні. */
        return button->stable;
    }

    return false;
}