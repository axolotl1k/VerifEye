#include "platform_uart.h"

#include "usart.h"

#include <stdint.h>
#include <string.h>

static uint8_t rx_byte;

static char incoming[PLATFORM_UART_LINE_CAPACITY];
static size_t incoming_length;
static bool discard_line;

static char completed[PLATFORM_UART_LINE_CAPACITY];
static volatile bool line_ready;

static volatile bool restart_required;

static void arm_receive(void)
{
    restart_required =
        HAL_UART_Receive_IT(&huart2, &rx_byte, 1U) != HAL_OK;
}

bool platform_uart_start(void)
{
    incoming_length = 0U;
    discard_line = false;
    line_ready = false;

    arm_receive();

    return !restart_required;
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart != &huart2)
    {
        return;
    }

    /*
     * Одномісна скринька:
     * поки готовий рядок не забрали, новий рядок відкидається.
     */
    if (line_ready)
    {
        incoming_length = 0U;
        discard_line = true;
    }

    if (rx_byte == '\r' || rx_byte == '\n')
    {
        if (!discard_line && incoming_length > 0U)
        {
            incoming[incoming_length] = '\0';

            memcpy(completed, incoming, incoming_length + 1U);

            __DMB();
            line_ready = true;
        }

        incoming_length = 0U;
        discard_line = false;
    }
    else if (!discard_line)
    {
        if (incoming_length < sizeof(incoming) - 1U)
        {
            incoming[incoming_length++] = (char)rx_byte;
        }
        else
        {
            /* Занадто довгий рядок відкидаємо повністю. */
            incoming_length = 0U;
            discard_line = true;
        }
    }

    arm_receive();
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    if (huart != &huart2)
    {
        return;
    }

    incoming_length = 0U;
    discard_line = true;
    restart_required = true;
}

bool platform_uart_read_line(char *buffer, size_t capacity)
{
    if (buffer == NULL || capacity == 0U)
    {
        return false;
    }

    const uint32_t saved_primask = __get_PRIMASK();
    __disable_irq();

    bool copied = false;

    if (line_ready)
    {
        const size_t length = strlen(completed);

        if (capacity > length)
        {
            memcpy(buffer, completed, length + 1U);
            line_ready = false;
            copied = true;
        }
    }

    /*
     * Після помилки відновлюємо приймання, якщо HAL уже
     * завершив попередню операцію.
     */
    if (restart_required &&
        huart2.RxState == HAL_UART_STATE_READY)
    {
        arm_receive();
    }

    __set_PRIMASK(saved_primask);

    return copied;
}

bool platform_uart_write(const char *text)
{
    if (text == NULL)
    {
        return false;
    }

    size_t remaining = strlen(text);

    while (remaining > 0U)
    {
        const uint16_t chunk = (uint16_t)(
            remaining > 128U ? 128U : remaining
        );

        if (HAL_UART_Transmit(&huart2,
                              (uint8_t *)text,
                              chunk,
                              100U) != HAL_OK)
        {
            return false;
        }

        text += chunk;
        remaining -= chunk;
    }

    return true;
}