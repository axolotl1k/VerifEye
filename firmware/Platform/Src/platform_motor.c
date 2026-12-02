#include "platform_motor.h"
#include "platform_perf.h"
#include "main.h"

static volatile bool stop_latched, stop_pending;
static volatile platform_motor_stop_t stop_event;

void platform_motor_set_enabled(bool enabled)
{
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    HAL_GPIO_WritePin(MOTOR_EN_GPIO_Port, MOTOR_EN_Pin,
                      enabled && !stop_latched ? GPIO_PIN_SET : GPIO_PIN_RESET);
    __set_PRIMASK(primask);
}

void platform_motor_latch_stop(uint32_t edge_ms, uint32_t edge_cycles)
{
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    if (!stop_latched)
    {
        stop_latched = true;
        HAL_GPIO_WritePin(MOTOR_EN_GPIO_Port, MOTOR_EN_Pin, GPIO_PIN_RESET);
        stop_event = (platform_motor_stop_t){edge_ms, edge_cycles, HAL_GetTick(), platform_perf_cycles()};
        stop_pending = true;
    }
    __set_PRIMASK(primask);
}

bool platform_motor_take_stop(platform_motor_stop_t *event)
{
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    const bool pending = stop_pending;
    if (pending)
    {
        *event = stop_event;
        stop_pending = false;
    }
    __set_PRIMASK(primask);
    return pending;
}

void platform_motor_acknowledge_stop(void)
{
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    if (!stop_pending) { stop_latched = false; }
    __set_PRIMASK(primask);
}
