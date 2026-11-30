#include "freertos_console.h"

#include "FreeRTOS.h"
#include "console.h"
#include "platform_uart.h"
#include "semphr.h"
#include "task.h"

#define CONSOLE_STACK_WORDS 1024U

static TaskHandle_t console_handle;
static SemaphoreHandle_t app_done;
static SemaphoreHandle_t tx_done;

static void wake_from_uart_isr(void)
{
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(console_handle, &woken);
    portYIELD_FROM_ISR(woken);
}

static void notify_app_done(void) { (void)xSemaphoreGive(app_done); }

static void wait_for_app(void) { (void)xSemaphoreTake(app_done, portMAX_DELAY); }

static void wake_from_tx_isr(void)
{
    BaseType_t woken = pdFALSE;
    (void)xSemaphoreGiveFromISR(tx_done, &woken);
    portYIELD_FROM_ISR(woken);
}

static bool wait_for_tx(void) { return xSemaphoreTake(tx_done, pdMS_TO_TICKS(100U)) == pdTRUE; }

static void console_task(void *argument)
{
    (void)argument;
    HAL_NVIC_SetPriority(USART2_IRQn, configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY, 0U);
    platform_uart_set_tx_wait(wait_for_tx, wake_from_tx_isr);
    platform_uart_set_rx_wakeup(wake_from_uart_isr);

    for (;;) {
        if (console_process()) { vTaskDelay(1U); }
        else {
            const TickType_t wait = platform_uart_rx_restarting() ? pdMS_TO_TICKS(10U) : portMAX_DELAY;
            (void)ulTaskNotifyTake(pdTRUE, wait);
        }
    }
}

bool freertos_console_start(void)
{
    app_done = xSemaphoreCreateBinary();
    tx_done = xSemaphoreCreateBinary();
    if (app_done == NULL || tx_done == NULL || xTaskCreate(console_task, "UART CLI", CONSOLE_STACK_WORDS, NULL,
                                       tskIDLE_PRIORITY + 2U, &console_handle) != pdPASS)
    {
        return false;
    }
    console_attach_task(wait_for_app, notify_app_done);
    return true;
}
