#include "unity.h"
#include "platform_perf.h"
#include "platform_uart.h"
#include "usart.h"

#include <stdio.h>

UART_HandleTypeDef huart2, huart3;
static uint8_t *receive_buffer;
static uint32_t cycles, mask;
static unsigned wakeups;
static unsigned tx_started, tx_aborted, tx_wakeups;
static bool tx_timed_out;

uint32_t __get_PRIMASK(void) { return mask; }
void __disable_irq(void) { mask = 1U; }
void __set_PRIMASK(uint32_t value) { mask = value; }
uint32_t platform_perf_cycles(void) { return cycles; }

unsigned HAL_UART_Receive_IT(UART_HandleTypeDef *port, uint8_t *buffer, uint16_t count)
{
    TEST_ASSERT_EQUAL_PTR(&huart2, port);
    TEST_ASSERT_EQUAL_UINT16(1U, count);
    receive_buffer = buffer;
    port->RxState = HAL_UART_STATE_BUSY_RX;
    return HAL_OK;
}

unsigned HAL_UART_Transmit(UART_HandleTypeDef *port, const uint8_t *buffer, uint16_t count, uint32_t timeout)
{
    (void)port;
    (void)buffer;
    (void)count;
    (void)timeout;
    return HAL_OK;
}

unsigned HAL_UART_Transmit_IT(UART_HandleTypeDef *port, const uint8_t *buffer, uint16_t count)
{
    TEST_ASSERT_EQUAL_PTR(&huart2, port);
    TEST_ASSERT_NOT_NULL(buffer);
    TEST_ASSERT_TRUE(count > 0U && count <= 128U);
    ++tx_started;
    return HAL_OK;
}

unsigned HAL_UART_AbortTransmit(UART_HandleTypeDef *port)
{
    TEST_ASSERT_EQUAL_PTR(&huart2, port);
    ++tx_aborted;
    return HAL_OK;
}

static void wake(void) { ++wakeups; }
static void tx_wake(void) { ++tx_wakeups; }

static bool wait_for_tx(void)
{
    if (tx_timed_out) { return false; }
    HAL_UART_TxCpltCallback(&huart2);
    return true;
}

void setUp(void)
{
    cycles = mask = 0U;
    wakeups = 0U;
    tx_started = tx_aborted = tx_wakeups = 0U;
    tx_timed_out = false;
    TEST_ASSERT_TRUE(platform_uart_start());
    platform_uart_set_rx_wakeup(wake);
    platform_uart_set_tx_wait(NULL, NULL);
}

void tearDown(void) {}

static void receive(const char *text)
{
    for (; *text != '\0'; ++text)
    {
        *receive_buffer = (uint8_t)*text;
        huart2.RxState = HAL_UART_STATE_READY;
        HAL_UART_RxCpltCallback(&huart2);
    }
}

static void pop(const char *expected, uint32_t timestamp)
{
    char line[PLATFORM_UART_LINE_CAPACITY];
    uint32_t received;
    TEST_ASSERT_TRUE(platform_uart_read_line(line, sizeof(line), &received));
    TEST_ASSERT_EQUAL_STRING(expected, line);
    TEST_ASSERT_EQUAL_UINT32(timestamp, received);
}

static void rx_preserves_line_order_timestamps_and_editing(void)
{
    cycles = 10U;
    receive("first\r\n");
    cycles = 20U;
    receive("secon\xD1\x96\x7F" "d\n");
    cycles = 30U;
    receive("\r");
    TEST_ASSERT_EQUAL_UINT(3U, wakeups);
    pop("first", 10U);
    pop("second", 20U);
    pop("", 30U);
}

static void rx_full_queue_drops_one_line_and_reuses_freed_space(void)
{
    char line[20];
    for (unsigned i = 0U; i < PLATFORM_UART_RX_LINES; ++i)
    {
        (void)snprintf(line, sizeof(line), "%u\r", i);
        cycles = i;
        receive(line);
    }
    receive("drop me\r");
    platform_uart_stats_t stats = platform_uart_get_stats();
    TEST_ASSERT_EQUAL_UINT32(1U, stats.dropped_lines);
    TEST_ASSERT_EQUAL_UINT32(1U, stats.queue_full_lines);
    TEST_ASSERT_EQUAL_UINT32(0U, stats.overflow_lines);
    pop("0", 0U);
    cycles = 99U;
    receive("new\r");
    for (unsigned i = 1U; i < PLATFORM_UART_RX_LINES; ++i)
    {
        (void)snprintf(line, sizeof(line), "%u", i);
        pop(line, i);
    }
    pop("new", 99U);
    TEST_ASSERT_EQUAL_UINT(PLATFORM_UART_RX_LINES + 1U, wakeups);
}

static void rx_recovers_after_error_and_discards_the_partial_line(void)
{
    receive("truncated");
    huart2.RxState = HAL_UART_STATE_READY;
    HAL_UART_ErrorCallback(&huart2);
    TEST_ASSERT_TRUE(platform_uart_rx_restarting());
    char line[PLATFORM_UART_LINE_CAPACITY];
    uint32_t timestamp;
    TEST_ASSERT_FALSE(platform_uart_read_line(line, sizeof(line), &timestamp));
    TEST_ASSERT_FALSE(platform_uart_rx_restarting());
    receive(" partial\rnext\r");
    pop("next", 0U);
    TEST_ASSERT_EQUAL_UINT32(1U, platform_uart_get_stats().rx_errors);
}

static void tx_waits_for_irq_completion_and_aborts_on_deadline(void)
{
    platform_uart_set_tx_wait(wait_for_tx, tx_wake);
    const uint8_t content[129] = {0};
    TEST_ASSERT_TRUE(platform_uart_write_bytes(content, sizeof(content)));
    TEST_ASSERT_EQUAL_UINT(2U, tx_started);
    TEST_ASSERT_EQUAL_UINT(2U, tx_wakeups);

    tx_timed_out = true;
    TEST_ASSERT_FALSE(platform_uart_write("timeout"));
    TEST_ASSERT_EQUAL_UINT(1U, tx_aborted);
    tx_timed_out = false;
    TEST_ASSERT_TRUE(platform_uart_write("next"));
    TEST_ASSERT_EQUAL_UINT(4U, tx_started);
    TEST_ASSERT_EQUAL_UINT(3U, tx_wakeups);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(rx_preserves_line_order_timestamps_and_editing);
    RUN_TEST(rx_full_queue_drops_one_line_and_reuses_freed_space);
    RUN_TEST(rx_recovers_after_error_and_discards_the_partial_line);
    RUN_TEST(tx_waits_for_irq_completion_and_aborts_on_deadline);
    return UNITY_END();
}
