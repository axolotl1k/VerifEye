#ifndef PLATFORM_ADC_H
#define PLATFORM_ADC_H

#include <stdbool.h>
#include <stdint.h>

bool platform_adc_read_raw(uint16_t *raw);

#endif