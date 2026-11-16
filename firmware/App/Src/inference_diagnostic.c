#if INFERENCE_DIAGNOSTIC
#include "inference_diagnostic.h"
#include "platform_inference.h"
#include <stdio.h>

enum { REPEATS = 5 };
typedef struct {
    uint32_t initial_cycles, min_cycles, avg_cycles, max_cycles;
    unsigned attempts;
} inference_timing_t;

_Alignas(32) struct {
    inference_setup_t setup;
    inference_case_t cases[INFERENCE_CASES];
    inference_timing_t timing[INFERENCE_CASES];
    unsigned completed, matching_classes, exact_outputs;
} g_inference_debug;

static unsigned long microseconds(uint32_t cycles)
{
    uint32_t hz = g_inference_debug.setup.clock_hz;
    return hz ? (unsigned long)((uint64_t)cycles * 1000000 / hz) : 0;
}

void inference_diagnostic_run(void)
{
    inference_setup_t *setup = &g_inference_debug.setup;
    if (setup->init != INFERENCE_PENDING) return;
    platform_inference_init(setup);
    printf("AI init=%u allocation=%u arena=%lu Hz=%lu init_us=%lu\r\n",
           (unsigned)setup->init, (unsigned)setup->allocation, (unsigned long)setup->arena_used,
           (unsigned long)setup->clock_hz, microseconds(setup->init_cycles));
    printf("AI ICache=%u DCache=%u DWT=%u\r\n", setup->icache, setup->dcache,
           setup->cycle_counter_enabled);
    if (setup->allocation != INFERENCE_OK) {
        platform_inference_publish(&g_inference_debug, sizeof(g_inference_debug));
        return;
    }
    for (unsigned i = 0; i < INFERENCE_CASES; ++i) {
        inference_case_t *r = &g_inference_debug.cases[i];
        inference_timing_t *t = &g_inference_debug.timing[i];
        uint64_t sum = 0;
        for (unsigned run = 0; run <= REPEATS; ++run) {
            platform_inference_reference(i, r);
            ++t->attempts;
            if (r->invoke != INFERENCE_OK || r->predicted_id != r->expected_id ||
                r->max_abs_difference != 0) {
                printf("AI case=%u run=%u status=%u expected=%u top=%u diff=%u\r\n",
                       i, run, (unsigned)r->invoke, r->expected_id, r->predicted_id,
                       r->max_abs_difference);
                break;
            }
            uint32_t cycles = r->invoke_cycles;
            if (run == 0) {
                t->initial_cycles = cycles;
            } else {
                sum += cycles;
                if (run == 1 || cycles < t->min_cycles) t->min_cycles = cycles;
                if (cycles > t->max_cycles) t->max_cycles = cycles;
            }
        }
        if (r->invoke == INFERENCE_OK && r->predicted_id == r->expected_id) {
            ++g_inference_debug.matching_classes;
            if (r->max_abs_difference == 0) {
                ++g_inference_debug.exact_outputs;
                t->avg_cycles = (uint32_t)(sum / REPEATS);
                printf("AI case=%u top=%u %s diff=0 initial_us=%lu repeats=%u "
                       "min_us=%lu avg_us=%lu max_us=%lu\r\n",
                       i, r->predicted_id, r->predicted_name, microseconds(t->initial_cycles),
                       REPEATS, microseconds(t->min_cycles), microseconds(t->avg_cycles),
                       microseconds(t->max_cycles));
            }
        }
        ++g_inference_debug.completed;
    }
    platform_inference_publish(&g_inference_debug, sizeof(g_inference_debug));
    printf("AI classes=%u/%u exact=%u/%u\r\n", g_inference_debug.matching_classes,
           INFERENCE_CASES, g_inference_debug.exact_outputs, INFERENCE_CASES);
    fflush(stdout);
}
#endif
