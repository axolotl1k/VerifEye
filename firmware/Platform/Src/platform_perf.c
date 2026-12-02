#include "platform_perf.h"
#include "main.h"

#define STACK_PAINT UINT32_C(0xA55AC33C)

void platform_perf_init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->LAR = 0xC5ACCE55U;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    __DSB();
    __ISB();
}

uint32_t platform_perf_cycles(void)
{
    return DWT->CYCCNT;
}

uint32_t platform_perf_ms(void)
{
    return HAL_GetTick();
}

uint32_t platform_perf_clock_hz(void)
{
    return (DWT->CTRL & DWT_CTRL_CYCCNTENA_Msk) != 0U ? SystemCoreClock : 0U;
}

uint32_t platform_perf_lock(void)
{
    const uint32_t state = __get_PRIMASK();
    __disable_irq();
    return state;
}

void platform_perf_unlock(uint32_t state) { __set_PRIMASK(state); }

platform_perf_memory_t platform_perf_memory(void)
{
    extern uint32_t _sstack, _estack;
    const volatile uint32_t *word = &_sstack;
    while ((uintptr_t)word < (uintptr_t)&_estack && *word == STACK_PAINT) { ++word; }

    return (platform_perf_memory_t){
        .stack_used = (uint32_t)((uintptr_t)&_estack - (uintptr_t)word),
        .stack_reserved = (uint32_t)((uintptr_t)&_estack - (uintptr_t)&_sstack),
        .heap_arena = platform_perf_heap_arena(),
        .heap_peak = platform_perf_heap_peak(),
    };
}
