#include "stm32f7xx_hal.h"

#define TIM6_COUNTER_HZ 100000U

/* HAL calls this at reset and again when the system clock changes. */
HAL_StatusTypeDef HAL_InitTick(uint32_t priority)
{
    if (priority >= (1U << __NVIC_PRIO_BITS)) {
        return HAL_ERROR;
    }

    uint32_t flash_latency;
    RCC_ClkInitTypeDef clocks;
    HAL_RCC_GetClockConfig(&clocks, &flash_latency);
    const uint32_t pclk1 = HAL_RCC_GetPCLK1Freq();
    uint32_t timer_clock = pclk1;
    if ((RCC->DCKCFGR1 & RCC_DCKCFGR1_TIMPRE) != 0U) {
        timer_clock = clocks.APB1CLKDivider <= RCC_HCLK_DIV4
                    ? HAL_RCC_GetHCLKFreq() : 4U * pclk1;
    } else if (clocks.APB1CLKDivider != RCC_HCLK_DIV1) {
        timer_clock = 2U * pclk1;
    }

    __HAL_RCC_TIM6_CLK_ENABLE();
    HAL_NVIC_DisableIRQ(TIM6_DAC_IRQn);
    TIM6->DIER = 0U;
    /* Only counter overflow should raise an interrupt. UG still loads PSC. */
    TIM6->CR1 = TIM_CR1_URS;
    TIM6->PSC = timer_clock / TIM6_COUNTER_HZ - 1U;
    TIM6->ARR = (TIM6_COUNTER_HZ / 1000U) * uwTickFreq - 1U;
    TIM6->EGR = TIM_EGR_UG;
    TIM6->SR = 0U;
    HAL_NVIC_ClearPendingIRQ(TIM6_DAC_IRQn);
    HAL_NVIC_SetPriority(TIM6_DAC_IRQn, priority, 0U);
    uwTickPrio = priority;
    HAL_NVIC_EnableIRQ(TIM6_DAC_IRQn);
    HAL_ResumeTick();
    TIM6->CR1 |= TIM_CR1_CEN;
    return HAL_OK;
}

void HAL_SuspendTick(void)
{
    TIM6->DIER &= ~TIM_DIER_UIE;
}

void HAL_ResumeTick(void)
{
    TIM6->DIER |= TIM_DIER_UIE;
}

void TIM6_DAC_IRQHandler(void)
{
    if ((TIM6->SR & TIM_SR_UIF) != 0U && (TIM6->DIER & TIM_DIER_UIE) != 0U) {
        TIM6->SR = 0U;
        HAL_IncTick();
    }
}
