#ifndef APP_H
#define APP_H

#include <stdbool.h>
#include <stdint.h>

bool app_init(void);
void app_process(uint32_t now_ms);

#endif