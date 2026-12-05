#ifndef PLATFORM_UART_H
#define PLATFORM_UART_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PLATFORM_UART_LINE_CAPACITY 128U
#define PLATFORM_UART_RX_LINES 32U

typedef struct {
    uint32_t overflow_lines;
    uint32_t dropped_lines;
    uint32_t rx_errors;
    uint32_t queue_full_lines;
} platform_uart_stats_t;

platform_uart_stats_t platform_uart_get_stats(void);
void platform_uart_reset_stats(void);
bool platform_uart_start(void);
void platform_uart_set_rx_wakeup(void (*wakeup)(void));
void platform_uart_set_tx_wait(bool (*wait)(void), void (*wakeup)(void));
bool platform_uart_rx_restarting(void);
bool platform_uart_read_line(char *buffer, size_t capacity, uint32_t *received_at_cycles);
bool platform_uart_tx_begin(const void *data, uint16_t size);
bool platform_uart_tx_complete(void);
void platform_uart_tx_abort(void);
bool platform_uart_write(const char *text);
bool platform_uart_write_bytes(const void *data, size_t size);
bool platform_uart_log_write_bytes(const void *data, size_t size);

#endif
