#include "platform_adc.h"

#include "adc.h"
#include "main.h"

#include <stddef.h>

bool platform_adc_read_raw(uint16_t *raw)
{
    if (raw == NULL)
    {
        return false;
    }

    HAL_GPIO_WritePin(ADC_TRACE_GPIO_Port,
                      ADC_TRACE_Pin,
                      GPIO_PIN_SET);

    bool ok = false;

    if (HAL_ADC_Start(&hadc1) == HAL_OK)
    {
        if (HAL_ADC_PollForConversion(&hadc1, 10U) == HAL_OK)
        {
            const uint16_t value =
                (uint16_t)HAL_ADC_GetValue(&hadc1);

            if (HAL_ADC_Stop(&hadc1) == HAL_OK)
            {
                *raw = value;
                ok = true;
            }
        }
        else
        {
            (void)HAL_ADC_Stop(&hadc1);
        }
    }

    HAL_GPIO_WritePin(ADC_TRACE_GPIO_Port,
                      ADC_TRACE_Pin,
                      GPIO_PIN_RESET);

    return ok;
}