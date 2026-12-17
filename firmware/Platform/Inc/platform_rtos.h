#ifndef PLATFORM_RTOS_H
#define PLATFORM_RTOS_H

#include <stdbool.h>
#include <stdint.h>

#define PLATFORM_RTOS_TASK_CAPACITY 8U

typedef struct {
    const char *name;
    uint32_t id, priority, stack_usable_bytes, stack_min_free_bytes;
    uint64_t cycles;
} platform_rtos_task_t;

typedef struct {
    platform_rtos_task_t tasks[PLATFORM_RTOS_TASK_CAPACITY];
    uint32_t count, clock_hz, tick_hz, heap_reserved, heap_free, heap_min_free;
} platform_rtos_stats_t;

typedef enum { RTOS_TICK_HANDLER, RTOS_NOTIFY_SWITCH, RTOS_MODE_ISR_TO_TASK, RTOS_TIMING_COUNT } platform_rtos_timing_t;

typedef struct {
    uint32_t count, min_cycles, max_cycles;
    uint64_t sum_cycles;
} platform_rtos_timing_stats_t;

typedef struct {
    platform_rtos_timing_stats_t timings[RTOS_TIMING_COUNT];
    uint32_t trace_count, stop_offset_cycles;
    bool trace_has_stop;
} platform_rtos_overhead_t;

typedef struct {
    uint32_t offset_cycles, task_id;
} platform_rtos_trace_event_t;

bool platform_rtos_snapshot(platform_rtos_stats_t *stats);
void platform_rtos_measure_begin(bool trace);
void platform_rtos_measure_end(platform_rtos_overhead_t *overhead);
platform_rtos_trace_event_t platform_rtos_trace_event(uint32_t index);

#endif
