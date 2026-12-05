#include "qp_board.h"
#include "qp_control_signals.h"
#include "qp_diagnostics.h"
#include "adc.h"

static volatile uint32_t generation;

void qp_board_adc_enable(void)
{
    HAL_NVIC_SetPriority(ADC_IRQn, configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY, 0U);
    HAL_NVIC_ClearPendingIRQ(ADC_IRQn);
    HAL_NVIC_EnableIRQ(ADC_IRQn);
}

bool qp_board_adc_begin(uint32_t next_generation)
{
    generation = next_generation;
    ADC_TRACE_GPIO_Port->BSRR = ADC_TRACE_Pin;
    return HAL_ADC_Start_IT(&hadc1) == HAL_OK && HAL_ADC_GetError(&hadc1) == HAL_ADC_ERROR_NONE;
}

bool qp_board_adc_end(void)
{
    HAL_NVIC_DisableIRQ(ADC_IRQn);
    generation = 0U;
    const bool stopped = HAL_ADC_Stop_IT(&hadc1) == HAL_OK;
    __HAL_ADC_CLEAR_FLAG(&hadc1, ADC_FLAG_EOC | ADC_FLAG_OVR);
    HAL_NVIC_ClearPendingIRQ(ADC_IRQn);
    HAL_NVIC_EnableIRQ(ADC_IRQn);
    ADC_TRACE_GPIO_Port->BSRR = (uint32_t)ADC_TRACE_Pin << 16U;
    return stopped;
}

static void adc_done(bool ok)
{
    const uint32_t current = generation;
    if (current == 0U) { return; }
    generation = 0U;
    const uint16_t raw = (uint16_t)HAL_ADC_GetValue(&hadc1);
    BaseType_t woken = pdFALSE;
    qp_adc_done_evt_t *done;
    Q_NEW_X_FROM_ISR(done, qp_adc_done_evt_t, 4U, QP_ADC_DONE_SIG);
    if (done == NULL) {
        qp_diag_count_drop(qp_adc_ao);
    } else {
        done->generation = current;
        done->raw = raw;
        done->ok = ok;
        if (!QACTIVE_POST_X_FROM_ISR(qp_adc_ao, &done->super, 0U, &woken, NULL)) {
            qp_diag_count_drop(qp_adc_ao);
        }
    }
    portYIELD_FROM_ISR(woken);
}

void ADC_IRQHandler(void)
{
    HAL_ADC_IRQHandler(&hadc1);
}

void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *adc)
{
    if (adc == &hadc1) {
        adc_done(__HAL_ADC_GET_FLAG(adc, ADC_FLAG_OVR) == RESET);
    }
}

void HAL_ADC_ErrorCallback(ADC_HandleTypeDef *adc)
{
    if (adc == &hadc1) { adc_done(false); }
}
