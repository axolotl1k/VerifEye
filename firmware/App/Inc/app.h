#ifndef APP_H
#define APP_H

#include <stdbool.h>
#include <stdint.h>

#define APP_ADC_PERIOD_MS 2U

typedef struct {
    uint32_t sampled_ms, sampled_cycles;
    uint16_t raw;
    bool ok;
} app_adc_sample_t;

bool app_init(void);
void app_process(uint32_t now_ms);
app_adc_sample_t app_adc_sample(uint32_t now_ms);
void app_process_with_adc(uint32_t now_ms, const app_adc_sample_t *sample);

#endif
