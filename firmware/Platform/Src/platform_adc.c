#include "platform_adc.h"
#include "adc.h"

#include <stddef.h>

bool platform_adc_read_raw(uint16_t *raw)
{
    if (raw == NULL)
    {
        return false;
    }

    if (HAL_ADC_Start(&hadc1) != HAL_OK)
    {
        return false;
    }

    if (HAL_ADC_PollForConversion(&hadc1, 10U) != HAL_OK)
    {
        HAL_ADC_Stop(&hadc1);
        return false;
    }

    const uint16_t value = (uint16_t)HAL_ADC_GetValue(&hadc1);

    if (HAL_ADC_Stop(&hadc1) != HAL_OK)
    {
        return false;
    }

    *raw = value;
    return true;
}