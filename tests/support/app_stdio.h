#ifndef APP_TEST_STDIO_H
#define APP_TEST_STDIO_H
#include <stdio.h>
int test_printf(const char *format, ...);
int test_fflush(FILE *stream);
#define printf test_printf
#define fflush test_fflush
#endif
