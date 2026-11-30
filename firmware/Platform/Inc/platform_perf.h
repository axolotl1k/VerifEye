#ifndef PLATFORM_PERF_H
#define PLATFORM_PERF_H

#include <stdint.h>

typedef struct {
    uint32_t stack_used, stack_reserved, heap_arena, heap_peak;
} platform_perf_memory_t;

void platform_perf_init(void);
uint32_t platform_perf_cycles(void);
uint32_t platform_perf_ms(void);
uint32_t platform_perf_clock_hz(void);
uint32_t platform_perf_lock(void);
void platform_perf_unlock(uint32_t state);
platform_perf_memory_t platform_perf_memory(void);
uint32_t platform_perf_heap_arena(void);
uint32_t platform_perf_heap_peak(void);

#endif
