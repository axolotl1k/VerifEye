#include "platform_uart.h"
#include "platform_perf.h"

#include "usart.h"

#include <stdint.h>
#include <string.h>

static uint8_t rx_byte;

static char incoming[PLATFORM_UART_LINE_CAPACITY];
static size_t incoming_length;
static bool discard_line;
static bool previous_was_cr;

static char completed[PLATFORM_UART_LINE_CAPACITY];
static volatile uint32_t completed_at_cycles;
static volatile bool line_ready;

static volatile bool restart_required;
static volatile platform_uart_stats_t stats;

platform_uart_stats_t platform_uart_get_stats(void)
{
    const uint32_t saved_primask = __get_PRIMASK();
    __disable_irq();
    platform_uart_stats_t current = stats;
    __set_PRIMASK(saved_primask);
    return current;
}

void platform_uart_reset_stats(void)
{
    const uint32_t saved_primask = __get_PRIMASK();
    __disable_irq();
    stats = (platform_uart_stats_t){0};
    __set_PRIMASK(saved_primask);
}

static void arm_receive(void)
{
    restart_required =
        HAL_UART_Receive_IT(&huart2, &rx_byte, 1U) != HAL_OK;
}

bool platform_uart_start(void)
{
    incoming_length = 0U;
    discard_line = false;
    previous_was_cr = false;
    line_ready = false;
    platform_uart_reset_stats();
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
    const bool paired_lf = rx_byte == '\n' && previous_was_cr;
    previous_was_cr = rx_byte == '\r';
    if (paired_lf)
    {
        arm_receive();
        return;
    }

    const bool terminator = rx_byte == '\r' || rx_byte == '\n';
    if (line_ready && !terminator && !discard_line)
    {
        ++stats.dropped_lines;
        incoming_length = 0U;
        discard_line = true;
    }

    if (terminator)
    {
        if (!discard_line && !line_ready)
        {
            incoming[incoming_length] = '\0';

            memcpy(completed, incoming, incoming_length + 1U);
            completed_at_cycles = platform_perf_cycles();

            __DMB();
            line_ready = true;
        }

        incoming_length = 0U;
        discard_line = false;
    }
    else if (!discard_line)
    {
        if (rx_byte == 0x08U || rx_byte == 0x7FU)
        {
            while (incoming_length > 0U)
            {
                --incoming_length;
                if (((uint8_t)incoming[incoming_length] & 0xC0U) != 0x80U) { break; }
            }
        }
        else if ((rx_byte == '\t' || rx_byte >= 0x20U) &&
                 incoming_length < sizeof(incoming) - 1U)
        {
            incoming[incoming_length++] = (char)rx_byte;
        }
        else
        {
            if (incoming_length == sizeof(incoming) - 1U) { ++stats.overflow_lines; }
            else { ++stats.dropped_lines; }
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

    ++stats.rx_errors;
    previous_was_cr = false;
    incoming_length = 0U;
    discard_line = true;
    restart_required = true;
}

bool platform_uart_read_line(char *buffer, size_t capacity, uint32_t *received_at_cycles)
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
            *received_at_cycles = completed_at_cycles;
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
    return text != NULL && platform_uart_write_bytes(text, strlen(text));
}

static bool write_bytes(UART_HandleTypeDef *port, const void *data, size_t remaining)
{
    if (data == NULL)
    {
        return false;
    }

    const uint8_t *bytes = data;

    while (remaining > 0U)
    {
        const uint16_t chunk = (uint16_t)(
            remaining > 128U ? 128U : remaining
        );

        if (HAL_UART_Transmit(port,
                              bytes,
                              chunk,
                              100U) != HAL_OK)
        {
            return false;
        }

        bytes += chunk;
        remaining -= chunk;
    }

    return true;
}

bool platform_uart_write_bytes(const void *data, size_t size)
{
    return write_bytes(&huart2, data, size);
}

bool platform_uart_log_write_bytes(const void *data, size_t size)
{
    return write_bytes(&huart3, data, size);
}
