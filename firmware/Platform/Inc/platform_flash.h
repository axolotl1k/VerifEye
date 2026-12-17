#ifndef PLATFORM_FLASH_H
#define PLATFORM_FLASH_H

#include "w25q64.h"

const w25q64_ops_t *platform_flash_get_ops(void);
w25q64_ops_t platform_flash_resumable_ops(void (*wait_ms)(uint32_t));

#endif
