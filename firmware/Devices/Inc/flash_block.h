#ifndef FLASH_BLOCK_H
#define FLASH_BLOCK_H

#include "w25q64.h"

#define FLASH_BLOCK_BYTES 4096U
#define FLASH_PAGE_BYTES 256U
#define FLASH_CAPACITY_BYTES 0x800000U

typedef struct {
    w25q64_t *flash;
    uint32_t offset, block_count;
} flash_block_t;

bool flash_block_init(flash_block_t *, w25q64_t *, uint32_t offset, uint32_t block_count);
bool flash_block_read(flash_block_t *, uint32_t block, uint32_t off, void *, size_t size);
bool flash_block_prog(flash_block_t *, uint32_t block, uint32_t off, const void *, size_t size);
bool flash_block_erase(flash_block_t *, uint32_t block);
bool flash_block_sync(flash_block_t *);

#endif
