#include "qp_io_private.h"

#include "qp_diagnostics.h"
#include "usart.h"

typedef union {
    qp_io_fs_request_t request;
    qp_io_fs_reply_t reply;
} filesystem_event_t;

static QF_MPOOL_EL(filesystem_event_t) filesystem_pool[6];
static const QEvt uart_event = QEVT_INITIALIZER(QP_IO_UART_SIG);

StackType_t *qp_io_flash_context(StackType_t *top, void (*entry)(void))
{
    /* Eight core registers, LR and sixteen callee-saved VFP registers. */
    enum { CORE_LR_SLOT = 8U, SAVED_WORDS = 25U };
    StackType_t *ctx = (StackType_t *)((uintptr_t)top & ~(uintptr_t)7U) - SAVED_WORDS;
    for (size_t i = 0U; i < SAVED_WORDS; ++i) { ctx[i] = 0U; }
    ctx[CORE_LR_SLOT] = (StackType_t)(uintptr_t)entry;
    return ctx;
}

__attribute__((naked, noinline))
void qp_io_flash_switch(StackType_t **suspended __attribute__((unused)),
                        StackType_t *resume __attribute__((unused)))
{
    __asm volatile(
        "vpush {s16-s31}\n"
        "push {r4-r11,lr}\n"
        "mov r2, sp\n"
        "str r2, [r0]\n"
        "mov sp, r1\n"
        "pop {r4-r11,lr}\n"
        "vpop {s16-s31}\n"
        "bx lr\n");
}

void qp_io_start(QActive *controller)
{
    QF_poolInit(filesystem_pool, sizeof(filesystem_pool), sizeof(filesystem_pool[0]));
    qp_io_storage_start(controller);
    qp_io_console_start(controller);
}

void qp_io_start_ao(QActive *ao, const char *name, uint8_t priority,
                    QEvtPtr *queue, uint16_t capacity, StackType_t *stack, size_t stack_bytes)
{
    QActive_setAttr(ao, TASK_NAME_ATTR, name);
    QActive_start(ao, QF_prioSpec(priority, 0U), queue, capacity, stack, stack_bytes, NULL);
    qp_diag_register(ao, name, capacity);
}

static void uart_irq(void)
{
    BaseType_t woken = pdFALSE;
    if (!QACTIVE_POST_X_FROM_ISR(qp_console_ao, &uart_event, 2U, &woken, NULL)) {
        qp_diag_count_drop(qp_console_ao);
    }
    portYIELD_FROM_ISR(woken);
}

void qp_io_uart_start(void)
{
    HAL_NVIC_DisableIRQ(USART2_IRQn);
    HAL_NVIC_SetPriority(USART2_IRQn, configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY, 0U);
    (void)platform_uart_start();
    platform_uart_set_rx_wakeup(uart_irq);
    platform_uart_set_tx_wait(NULL, uart_irq);
    HAL_NVIC_EnableIRQ(USART2_IRQn);
}
