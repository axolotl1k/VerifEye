#if INFERENCE_LIVE

#include "platform_monitor.h"
#include "main.h"

static const char infer_command[] = "infer";
static unsigned matched;
static bool discard_line;
static volatile bool infer_requested;

void platform_monitor_start(void)
{
    USART3->RQR = USART_RQR_RXFRQ;
    USART3->ICR = USART_ICR_ORECF | USART_ICR_FECF | USART_ICR_NCF | USART_ICR_PECF;
    HAL_NVIC_SetPriority(USART3_IRQn, 6, 0);
    USART3->CR1 |= USART_CR1_RXNEIE;
    HAL_NVIC_EnableIRQ(USART3_IRQn);
}

bool platform_monitor_take_infer(void)
{
    const uint32_t mask = __get_PRIMASK();
    __disable_irq();
    const bool requested = infer_requested;
    infer_requested = false;
    __set_PRIMASK(mask);
    return requested;
}

void USART3_IRQHandler(void)
{
    const uint32_t status = USART3->ISR;
    if ((status & (USART_ISR_ORE | USART_ISR_FE | USART_ISR_NE | USART_ISR_PE)) != 0U) {
        USART3->ICR = USART_ICR_ORECF | USART_ICR_FECF | USART_ICR_NCF | USART_ICR_PECF;
        discard_line = true;
    }
    if ((status & USART_ISR_RXNE) == 0U) return;
    const char byte = (char)USART3->RDR;
    if (byte == '\r' || byte == '\n') {
        if (!discard_line && matched == sizeof(infer_command) - 1)
            infer_requested = true;
        matched = 0;
        discard_line = false;
    } else if (!discard_line) {
        if (matched == sizeof(infer_command) - 1 || byte != infer_command[matched])
            discard_line = true;
        else
            ++matched;
    }
}

#endif
