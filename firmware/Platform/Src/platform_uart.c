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

static struct {
    char text[PLATFORM_UART_LINE_CAPACITY];
    size_t size;
    uint32_t received_at_cycles;
} completed[PLATFORM_UART_RX_LINES];
static unsigned read_index, write_index;
static volatile unsigned queued_lines;
static void (*volatile rx_wakeup)(void);
static bool (*tx_wait)(void);
static void (*volatile tx_wakeup)(void);
static volatile bool tx_complete;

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
    queued_lines = read_index = write_index = 0U;
    rx_wakeup = NULL;
    platform_uart_reset_stats();
    arm_receive();

    return !restart_required;
}

void platform_uart_set_rx_wakeup(void (*wakeup)(void))
{
    const uint32_t saved_primask = __get_PRIMASK();
    __disable_irq();
    rx_wakeup = wakeup;
    __set_PRIMASK(saved_primask);
}

void platform_uart_set_tx_wait(bool (*wait)(void), void (*wakeup)(void))
{
    tx_wait = wait;
    tx_wakeup = wakeup;
}

void HAL_UART_TxCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart == &huart2 && tx_wakeup != NULL)
    {
        tx_complete = true;
        tx_wakeup();
    }
}

bool platform_uart_rx_restarting(void) { return restart_required; }

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart != &huart2)
    {
        return;
    }

    const bool paired_lf = rx_byte == '\n' && previous_was_cr;
    previous_was_cr = rx_byte == '\r';
    if (paired_lf)
    {
        arm_receive();
        if (restart_required && rx_wakeup != NULL) { rx_wakeup(); }
        return;
    }

    const bool terminator = rx_byte == '\r' || rx_byte == '\n';
    bool notify = false;
    if (terminator)
    {
        if (!discard_line && queued_lines < PLATFORM_UART_RX_LINES)
        {
            incoming[incoming_length] = '\0';
            completed[write_index].received_at_cycles = platform_perf_cycles();
            completed[write_index].size = incoming_length + 1U;
            memcpy(completed[write_index].text, incoming, incoming_length + 1U);
            write_index = (write_index + 1U) % PLATFORM_UART_RX_LINES;
            ++queued_lines;
            notify = true;
        }
        else if (!discard_line)
        {
            ++stats.dropped_lines;
            ++stats.queue_full_lines;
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
    if ((notify || restart_required) && rx_wakeup != NULL) { rx_wakeup(); }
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
    if (rx_wakeup != NULL) { rx_wakeup(); }
}

bool platform_uart_read_line(char *buffer, size_t capacity, uint32_t *received_at_cycles)
{
    if (buffer == NULL || capacity == 0U || received_at_cycles == NULL)
    {
        return false;
    }

    const uint32_t saved_primask = __get_PRIMASK();
    __disable_irq();

    bool copied = false;

    if (queued_lines != 0U)
    {
        const size_t size = completed[read_index].size;
        if (capacity >= size)
        {
            memcpy(buffer, completed[read_index].text, size);
            *received_at_cycles = completed[read_index].received_at_cycles;
            read_index = (read_index + 1U) % PLATFORM_UART_RX_LINES;
            --queued_lines;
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

static bool write_chunk(UART_HandleTypeDef *port, const uint8_t *bytes, uint16_t count)
{
    if (port != &huart2 || tx_wait == NULL) { return HAL_UART_Transmit(port, bytes, count, 100U) == HAL_OK; }

    if (!platform_uart_tx_begin(bytes, count)) { return false; }
    while (!tx_complete)
    {
        if (!tx_wait() && !tx_complete)
        {
            platform_uart_tx_abort();
            return false;
        }
    }
    return true;
}

bool platform_uart_tx_begin(const void *data, uint16_t size)
{
    tx_complete = false;
    return HAL_UART_Transmit_IT(&huart2, data, size) == HAL_OK;
}

bool platform_uart_tx_complete(void) { return tx_complete; }

void platform_uart_tx_abort(void)
{
    (void)HAL_UART_AbortTransmit(&huart2);
    tx_complete = false;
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

        if (!write_chunk(port, bytes, chunk))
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
