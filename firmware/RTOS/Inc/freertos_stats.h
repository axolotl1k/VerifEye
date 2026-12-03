#ifndef FREERTOS_STATS_H
#define FREERTOS_STATS_H

#include <stdint.h>
#include "platform_rtos.h"

void freertos_runtime_start(void);
uint64_t freertos_runtime_cycles(void);
void freertos_probe_context_switch(void);
void freertos_record_timing(platform_rtos_timing_t metric, uint32_t cycles);
void freertos_trace_switch_in(uint32_t task_id);
void freertos_trace_stop(void);

#endif
