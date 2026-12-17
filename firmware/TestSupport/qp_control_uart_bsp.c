#include "qp_board.h"
#include "qp_control_signals.h"
#include "qp_diagnostics.h"
#include "platform_uart.h"

static const QEvt uart = QEVT_INITIALIZER(QP_TEST_UART_SIG);

static void wake_console(void)
{
    BaseType_t woken = pdFALSE;
    if (!QACTIVE_POST_X_FROM_ISR(qp_test_console_ao, &uart, 0U, &woken, NULL)) {
        qp_diag_count_drop(qp_test_console_ao);
    }
    portYIELD_FROM_ISR(woken);
}

void qp_board_test_uart_enable(void)
{
    HAL_NVIC_SetPriority(USART2_IRQn, configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY, 0U);
    if (!platform_uart_start()) { qp_board_control_fault(); }
    platform_uart_set_rx_wakeup(wake_console);
}
