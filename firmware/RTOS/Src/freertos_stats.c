#include "freertos_stats.h"

#include "FreeRTOS.h"
#include "platform_perf.h"
#include "platform_rtos.h"
#include "task.h"

#define TRACE_CAPACITY 128U
#define TRACE_SWITCHES_AFTER_STOP 24U

static struct {
    uint32_t at_cycles, task_id;
} trace_events[TRACE_CAPACITY];
static uint32_t trace_next, trace_count, stop_cycles, trace_remaining;
static bool stop_marked;
static volatile bool measuring, tracing;
static platform_rtos_timing_stats_t timings[RTOS_TIMING_COUNT];
static uint32_t previous_cycles;
static uint64_t runtime_cycles;

extern void xPortSysTickHandler(void);

void SysTick_Handler(void)
{
    if (measuring)
    {
        const uint32_t entered = platform_perf_cycles();
        xPortSysTickHandler();
        freertos_record_timing(RTOS_TICK_HANDLER, platform_perf_cycles() - entered);
    }
    else { xPortSysTickHandler(); }
}

void freertos_runtime_start(void)
{
    previous_cycles = platform_perf_cycles();
    runtime_cycles = 0U;
}

uint64_t freertos_runtime_cycles(void)
{
    const uint32_t lock = platform_perf_lock();
    const uint32_t now = platform_perf_cycles();
    runtime_cycles += (uint32_t)(now - previous_cycles);
    previous_cycles = now;
    const uint64_t cycles = runtime_cycles;
    platform_perf_unlock(lock);
    return cycles;
}

void freertos_record_timing(platform_rtos_timing_t metric, uint32_t cycles)
{
    if (!measuring) { return; }
    platform_rtos_timing_stats_t *const stats = &timings[metric];
    if (stats->count == 0U || cycles < stats->min_cycles) { stats->min_cycles = cycles; }
    if (cycles > stats->max_cycles) { stats->max_cycles = cycles; }
    stats->sum_cycles += cycles;
    ++stats->count;
}

void freertos_trace_switch_in(uint32_t task_id)
{
    if (!tracing) { return; }
    trace_events[trace_next].at_cycles = platform_perf_cycles();
    trace_events[trace_next].task_id = task_id;
    trace_next = (trace_next + 1U) % TRACE_CAPACITY;
    if (trace_count < TRACE_CAPACITY) { ++trace_count; }
    if (stop_marked && --trace_remaining == 0U) { tracing = false; }
}

void freertos_trace_stop(void)
{
    if (!tracing || stop_marked) { return; }
    stop_cycles = platform_perf_cycles();
    trace_remaining = TRACE_SWITCHES_AFTER_STOP;
    stop_marked = true;
}

void platform_rtos_measure_begin(bool trace)
{
    const uint32_t lock = platform_perf_lock();
    for (uint32_t i = 0U; i < RTOS_TIMING_COUNT; ++i) { timings[i] = (platform_rtos_timing_stats_t){0}; }
    trace_next = trace_count = 0U;
    stop_marked = false;
    tracing = false;
    measuring = true;
    platform_perf_unlock(lock);

    freertos_probe_context_switch();
    tracing = trace;
}

static uint32_t trace_first(void) { return (trace_next + TRACE_CAPACITY - trace_count) % TRACE_CAPACITY; }

void platform_rtos_measure_end(platform_rtos_overhead_t *overhead)
{
    const uint32_t lock = platform_perf_lock();
    measuring = tracing = false;
    platform_perf_unlock(lock);

    for (uint32_t i = 0U; i < RTOS_TIMING_COUNT; ++i) { overhead->timings[i] = timings[i]; }
    overhead->trace_count = trace_count;
    overhead->trace_has_stop = stop_marked && trace_count != 0U;
    overhead->stop_offset_cycles = overhead->trace_has_stop ? stop_cycles - trace_events[trace_first()].at_cycles : 0U;
}

platform_rtos_trace_event_t platform_rtos_trace_event(uint32_t index)
{
    const uint32_t first = trace_first();
    const uint32_t slot = (first + index) % TRACE_CAPACITY;
    return (platform_rtos_trace_event_t){trace_events[slot].at_cycles - trace_events[first].at_cycles,
                                        trace_events[slot].task_id};
}

bool platform_rtos_snapshot(platform_rtos_stats_t *stats)
{
    TaskStatus_t tasks[PLATFORM_RTOS_TASK_CAPACITY];
    const uint32_t hz = platform_perf_clock_hz();
    if (hz == 0U) { return false; }

    const UBaseType_t count = uxTaskGetSystemState(tasks, PLATFORM_RTOS_TASK_CAPACITY, NULL);
    if (count == 0U) { return false; }
    stats->clock_hz = hz;
    stats->tick_hz = configTICK_RATE_HZ;
    stats->count = count;
#if configSUPPORT_DYNAMIC_ALLOCATION
    stats->heap_reserved = configTOTAL_HEAP_SIZE;
    stats->heap_free = xPortGetFreeHeapSize();
    stats->heap_min_free = xPortGetMinimumEverFreeHeapSize();
#else
    stats->heap_reserved = 0U;
    stats->heap_free = 0U;
    stats->heap_min_free = 0U;
#endif
    for (UBaseType_t i = 0U; i < count; ++i)
    {
        stats->tasks[i] = (platform_rtos_task_t){
            .name = tasks[i].pcTaskName,
            .id = tasks[i].xTaskNumber,
            .priority = tasks[i].uxCurrentPriority,
            .stack_usable_bytes = (uint32_t)(tasks[i].pxEndOfStack - tasks[i].pxStackBase + 1) * sizeof(StackType_t),
            .stack_min_free_bytes = (uint32_t)tasks[i].usStackHighWaterMark * sizeof(StackType_t),
            .cycles = tasks[i].ulRunTimeCounter,
        };
    }
    return true;
}
