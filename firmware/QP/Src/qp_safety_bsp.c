#include "qp_board.h"
#include "qp_control_signals.h"
#include "freertos_stats.h"
#include "platform_perf.h"

void qp_board_enable_buttons(void)
{
    HAL_NVIC_SetPriority(BTN_MODE_EXTI_IRQn, configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY, 0U);
    __HAL_GPIO_EXTI_CLEAR_IT(BTN_TRIG_Pin | BTN_MODE_Pin);
    HAL_NVIC_ClearPendingIRQ(BTN_MODE_EXTI_IRQn);
    HAL_NVIC_EnableIRQ(BTN_MODE_EXTI_IRQn);
}

bool qp_board_button_pressed(bool mode)
{
    return HAL_GPIO_ReadPin(mode ? BTN_MODE_GPIO_Port : BTN_TRIG_GPIO_Port,
                            mode ? BTN_MODE_Pin : BTN_TRIG_Pin) == GPIO_PIN_RESET;
}

void qp_board_trace_stop(void)
{
    freertos_trace_stop();
}

void qp_board_trace_mode(uint32_t edge_cycles)
{
    const uint32_t elapsed = platform_perf_cycles() - edge_cycles;
    if (elapsed <= INT32_MAX) { freertos_record_timing(RTOS_MODE_ISR_TO_TASK, elapsed); }
}

void freertos_probe_context_switch(void)
{
    for (unsigned i = 0U; i < 16U; ++i) {
        qp_stop_probe_evt_t *probe = Q_NEW(qp_stop_probe_evt_t, QP_SAFETY_PROBE_SIG);
        probe->sent_cycles = platform_perf_cycles();
        QACTIVE_POST(qp_safety_ao, &probe->super, NULL);
    }
}

void qp_board_trace_probe(uint32_t sent_cycles)
{
    freertos_record_timing(RTOS_NOTIFY_SWITCH, platform_perf_cycles() - sent_cycles);
}

static void post_edge(bool mode, uint32_t at_ms, uint32_t at_cycles, BaseType_t *woken)
{
    const uint16_t pin = mode ? BTN_MODE_Pin : BTN_TRIG_Pin;
    if (__HAL_GPIO_EXTI_GET_IT(pin) == 0U) { return; }
    __HAL_GPIO_EXTI_CLEAR_IT(pin);
    qp_button_edge_evt_t *edge = Q_NEW_FROM_ISR(qp_button_edge_evt_t, QP_BUTTON_EDGE_SIG);
    edge->mode = mode;
    edge->pressed = qp_board_button_pressed(mode);
    edge->edge_ms = at_ms;
    edge->edge_cycles = at_cycles;
    QACTIVE_POST_FROM_ISR(qp_safety_ao, &edge->super, woken, NULL);
}

void qp_safety_button_irq(void)
{
    BaseType_t woken = pdFALSE;
    const uint32_t at_cycles = platform_perf_cycles();
    const uint32_t at_ms = platform_perf_ms();
    post_edge(true, at_ms, at_cycles, &woken);
    post_edge(false, at_ms, at_cycles, &woken);
    portYIELD_FROM_ISR(woken);
}
