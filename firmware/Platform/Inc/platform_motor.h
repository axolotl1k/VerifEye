#ifndef PLATFORM_MOTOR_H
#define PLATFORM_MOTOR_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t edge_ms, edge_cycles;
    uint32_t stopped_ms, stopped_cycles;
} platform_motor_stop_t;

void platform_motor_set_enabled(bool enabled);
void platform_motor_latch_stop(uint32_t edge_ms, uint32_t edge_cycles);
bool platform_motor_take_stop(platform_motor_stop_t *event);
void platform_motor_acknowledge_stop(void);

#endif
