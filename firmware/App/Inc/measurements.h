#ifndef APP_MEASUREMENTS_H
#define APP_MEASUREMENTS_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    MEASURE_LOOP, MEASURE_DIAGNOSTICS, MEASURE_ADC, MEASURE_BUTTONS, MEASURE_FSM, MEASURE_CLI,
    MEASURE_ADC_INTERVAL, MEASURE_ADC_JITTER, MEASURE_UART_REPLY, MEASURE_FLASH,
    MEASURE_TRIGGER, MEASURE_STOP, MEASURE_BEAM_SAMPLE,
    MEASURE_VSYNC, MEASURE_PREPROCESS, MEASURE_INVOKE, MEASURE_INFERENCE,
    MEASURE_FULL_CYCLE, MEASURE_STOP_SYSTICK, MEASURE_COUNT
} measurement_t;

bool measurements_start(char scenario);
bool measurements_stop(void);
bool measurements_active(void);
bool measurements_report_tasks(void);
uint32_t measurements_loop_start(uint32_t now_ms);
uint32_t measurements_mark(void);
uint32_t measurements_task_end(measurement_t task, uint32_t started);
uint32_t measurements_adc_start(uint32_t now_ms);
uint32_t measurements_adc_end(uint32_t started);
void measurements_record(measurement_t metric, uint32_t value);
void measurements_console_done(uint32_t started_cycles, bool reply_complete, uint32_t received_cycles);
void measurements_flash_write(uint32_t started_ms, uint32_t started_cycles, uint32_t elapsed_cycles);
void measurements_reaction(measurement_t metric, uint32_t edge_ms, uint32_t edge_cycles);
void measurements_reaction_at(measurement_t metric, uint32_t edge_ms, uint32_t edge_cycles,
                              uint32_t at_ms, uint32_t at_cycles);
void measurements_cycle_complete(uint32_t triggered_ms);

#endif
