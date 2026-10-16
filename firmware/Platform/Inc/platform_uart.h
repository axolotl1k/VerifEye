#ifndef PLATFORM_UART_H
#define PLATFORM_UART_H

#include <stdbool.h>
#include <stddef.h>

#define PLATFORM_UART_LINE_CAPACITY 128U

bool platform_uart_start(void);
bool platform_uart_read_line(char *buffer, size_t capacity);
bool platform_uart_write(const char *text);

#endif