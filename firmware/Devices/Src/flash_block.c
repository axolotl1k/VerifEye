#include "flash_block.h"

static bool valid(const flash_block_t *b)
{
    return b != NULL && b->flash != NULL &&
           b->offset < FLASH_CAPACITY_BYTES && b->offset % FLASH_BLOCK_BYTES == 0U &&
           b->block_count >= 2U &&
           b->block_count <= (FLASH_CAPACITY_BYTES - b->offset) / FLASH_BLOCK_BYTES;
}

bool flash_block_init(flash_block_t *b, w25q64_t *flash, uint32_t offset, uint32_t count)
{
    if (b == NULL) { return false; }
    *b = (flash_block_t){flash, offset, count};
    if (!valid(b) || flash->ops.transfer == NULL || flash->ops.select == NULL ||
        flash->ops.get_time_ms == NULL || flash->ops.delay_ms == NULL) {
        *b = (flash_block_t){0};
        return false;
    }
    return true;
}

static bool range(const flash_block_t *b, uint32_t block, uint32_t off, size_t size)
{
    return valid(b) && block < b->block_count && off < FLASH_BLOCK_BYTES &&
           size > 0U && size <= FLASH_BLOCK_BYTES - off;
}

bool flash_block_read(flash_block_t *b, uint32_t block, uint32_t off, void *data, size_t size)
{
    if (data == NULL || !range(b, block, off, size)) { return false; }
    return w25q64_read(b->flash, b->offset + block * FLASH_BLOCK_BYTES + off, data, size);
}

bool flash_block_prog(flash_block_t *b, uint32_t block, uint32_t off,
                      const void *data, size_t size)
{
    if (data == NULL || !range(b, block, off, size)) { return false; }
    uint32_t address = b->offset + block * FLASH_BLOCK_BYTES + off;
    const uint8_t *bytes = data;
    while (size > 0U) {
        size_t chunk = FLASH_PAGE_BYTES - address % FLASH_PAGE_BYTES;
        if (chunk > size) { chunk = size; }
        if (!w25q64_program_page(b->flash, address, bytes, chunk)) { return false; }
        address += (uint32_t)chunk;
        bytes += chunk;
        size -= chunk;
    }
    return true;
}

bool flash_block_erase(flash_block_t *b, uint32_t block)
{
    return valid(b) && block < b->block_count &&
           w25q64_erase_sector(b->flash, b->offset + block * FLASH_BLOCK_BYTES);
}

bool flash_block_sync(flash_block_t *b)
{
    return valid(b) && w25q64_sync(b->flash);
}
