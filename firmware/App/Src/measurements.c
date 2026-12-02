#include "measurements.h"
#include "platform_perf.h"
#include "platform_uart.h"

#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>

typedef struct {
    uint64_t sum;
    uint32_t count, min, max;
} samples_t;

static const char *const names[MEASURE_COUNT] = {
    "loop_period", "diagnostics_task", "adc_task", "buttons_task", "fsm_task", "console_task",
    "adc_period", "adc_abs_jitter", "uart_reply", "flash_write",
    "trigger_accept", "stop_response", "beam_sample_to_inspection",
    "vsync_dma", "preprocess", "invoke", "inference_total", "box_cycle", "stop_systick"
};

static struct {
    samples_t stats[MEASURE_COUNT];
    platform_perf_memory_t initial_memory;
    platform_uart_stats_t initial_uart;
    uint64_t task_cycles;
    uint32_t hz, start_ms, start_cycles, last_loop, last_adc, last_adc_ms, adc_missed;
    char scenario;
    atomic_bool running;
    bool adc_seen;
} run;

bool measurements_active(void)
{
    return run.scenario != '\0';
}

bool measurements_start(char scenario)
{
    if (measurements_active() || scenario < '1' || scenario > '3') { return false; }
    const uint32_t hz = platform_perf_clock_hz();
    if (hz < 1000U) { return false; }

    for (unsigned i = 0; i < MEASURE_COUNT; ++i) { run.stats[i] = (samples_t){0}; }
    run.initial_memory = platform_perf_memory();
    run.initial_uart = platform_uart_get_stats();
    run.task_cycles = 0U;
    run.adc_missed = 0U;
    run.adc_seen = false;
    run.hz = hz;
    run.scenario = scenario;
    printf("MEASURE BEGIN scenario=S%c clock_hz=%" PRIu32 "\r\n", scenario, hz);
    return true;
}

void measurements_record(measurement_t metric, uint32_t value)
{
    if (!run.running) { return; }
    samples_t *stats = &run.stats[metric];
    if (stats->count == 0U || value < stats->min) { stats->min = value; }
    if (value > stats->max) { stats->max = value; }
    stats->sum += value;
    ++stats->count;
}

void measurements_flash_write(uint32_t started_ms, uint32_t started_cycles, uint32_t elapsed_cycles)
{
    if (!run.running || started_ms - run.start_ms > INT32_MAX ||
        (started_ms == run.start_ms && (int32_t)(started_cycles - run.start_cycles) < 0))
    {
        return;
    }
    measurements_record(MEASURE_FLASH, elapsed_cycles);
}

void measurements_console_done(uint32_t started_cycles, bool reply_complete, uint32_t received_cycles)
{
    const uint32_t finished = platform_perf_cycles();
    const uint32_t lock = platform_perf_lock();
    measurements_record(MEASURE_CLI, finished - started_cycles);
    if (reply_complete) { measurements_record(MEASURE_UART_REPLY, finished - received_cycles); }
    platform_perf_unlock(lock);
}

uint32_t measurements_mark(void)
{
    return run.running ? platform_perf_cycles() : 0U;
}

uint32_t measurements_loop_start(uint32_t now_ms)
{
    if (!measurements_active()) { return 0U; }
    const uint32_t cycles = platform_perf_cycles();
    if (run.running)
    {
        measurements_record(MEASURE_LOOP, cycles - run.last_loop);
    }
    else
    {
        run.start_ms = now_ms;
        run.start_cycles = cycles;
        run.running = true;
    }
    run.last_loop = cycles;
    return cycles;
}

uint32_t measurements_task_end(measurement_t task, uint32_t started)
{
    if (!run.running) { return 0U; }
    const uint32_t now = platform_perf_cycles();
    const uint32_t elapsed = now - started;
    measurements_record(task, elapsed);
    run.task_cycles += elapsed;
    return now;
}

uint32_t measurements_adc_start(uint32_t now_ms)
{
    if (!run.running) { return 0U; }
    const uint32_t now = platform_perf_cycles();
    if (run.adc_seen)
    {
        const uint32_t interval = now - run.last_adc;
        const uint32_t period = run.hz / 500U;
        measurements_record(MEASURE_ADC_INTERVAL, interval);
        measurements_record(MEASURE_ADC_JITTER, interval >= period ? interval - period : period - interval);
        const uint32_t slots = (now_ms - run.last_adc_ms) / 2U;
        if (slots > 1U) { run.adc_missed += slots - 1U; }
    }
    run.last_adc = now;
    run.last_adc_ms = now_ms;
    run.adc_seen = true;
    return now;
}

uint32_t measurements_adc_end(uint32_t started)
{
    const uint32_t now = platform_perf_cycles();
    /* The app sections already include any time spent preempted by ADC. */
    measurements_record(MEASURE_ADC, now - started);
    return now;
}

void measurements_reaction(measurement_t metric, uint32_t edge_ms, uint32_t edge_cycles)
{
    if (!run.running) { return; }
    const uint32_t now_cycles = platform_perf_cycles();
    measurements_reaction_at(metric, edge_ms, edge_cycles, platform_perf_ms(), now_cycles);
}

void measurements_reaction_at(measurement_t metric, uint32_t edge_ms, uint32_t edge_cycles,
                              uint32_t at_ms, uint32_t at_cycles)
{
    if (!run.running) { return; }
    const uint32_t elapsed_ms = at_ms - edge_ms;
    const uint32_t run_elapsed_ms = at_ms - run.start_ms;
    if (run_elapsed_ms > INT32_MAX || elapsed_ms > run_elapsed_ms ||
        (edge_ms == run.start_ms && (int32_t)(edge_cycles - run.start_cycles) < 0) ||
        elapsed_ms >= UINT32_MAX / (run.hz / 1000U))
    {
        return;
    }
    measurements_record(metric, at_cycles - edge_cycles);
    if (metric == MEASURE_STOP) { measurements_record(MEASURE_STOP_SYSTICK, elapsed_ms * 1000U); }
}

void measurements_cycle_complete(uint32_t triggered_ms)
{
    if (!run.running) { return; }
    const uint32_t now_ms = platform_perf_ms();
    const uint32_t elapsed_ms = now_ms - triggered_ms;
    if (elapsed_ms <= now_ms - run.start_ms && elapsed_ms <= UINT32_MAX / 1000U)
    {
        measurements_record(MEASURE_FULL_CYCLE, elapsed_ms * 1000U);
    }
}

static uint32_t to_us(unsigned metric, uint32_t value)
{
    return metric < MEASURE_VSYNC ? (uint32_t)((uint64_t)value * 1000000U / run.hz) : value;
}

bool measurements_stop(void)
{
    if (!run.running) { return false; }
    const uint32_t elapsed_ms = platform_perf_ms() - run.start_ms;
    const uint64_t cycles = run.stats[MEASURE_LOOP].sum + (platform_perf_cycles() - run.last_loop);
    run.running = false;
    const char scenario = run.scenario;
    run.scenario = '\0';
    const platform_perf_memory_t memory = platform_perf_memory();
    const platform_uart_stats_t uart = platform_uart_get_stats();
    const uint32_t task_permille = cycles != 0U ? (uint32_t)(run.task_cycles * 1000U / cycles) : 0U;

    printf("MEASURE RESULT scenario=S%c elapsed_ms=%" PRIu32 " task_load_permille=%" PRIu32
           " adc_missed_slots=%" PRIu32 "\r\n", scenario, elapsed_ms, task_permille, run.adc_missed);
    printf("MEASURE MEMORY stack_start=%" PRIu32 " stack_peak_boot=%" PRIu32
           " stack_reserved=%" PRIu32 " heap_start=%" PRIu32 " heap_arena=%" PRIu32
           " heap_peak_boot=%" PRIu32 "\r\n", run.initial_memory.stack_used, memory.stack_used,
           memory.stack_reserved, run.initial_memory.heap_arena, memory.heap_arena, memory.heap_peak);
    printf("MEASURE UART overflow_lines=%" PRIu32 " dropped_lines=%" PRIu32 " rx_errors=%" PRIu32 "\r\n",
           uart.overflow_lines - run.initial_uart.overflow_lines,
           uart.dropped_lines - run.initial_uart.dropped_lines, uart.rx_errors - run.initial_uart.rx_errors);
    printf("MEASURE UART_QUEUE full_lines=%" PRIu32 "\r\n", uart.queue_full_lines - run.initial_uart.queue_full_lines);
    for (unsigned i = 0; i < MEASURE_COUNT; ++i)
    {
        const samples_t *metric = &run.stats[i];
        if (metric->count == 0U) { printf("MEASURE METRIC name=%s n=0\r\n", names[i]); }
        else
        {
            printf("MEASURE METRIC name=%s n=%" PRIu32 " min_us=%" PRIu32
                   " avg_us=%" PRIu32 " max_us=%" PRIu32 "\r\n", names[i], metric->count,
                   to_us(i, metric->min), to_us(i, (uint32_t)(metric->sum / metric->count)),
                   to_us(i, metric->max));
        }
    }
    printf("MEASURE END scenario=S%c\r\n", scenario);
    fflush(stdout);
    return true;
}
