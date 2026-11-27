#ifndef W25Q64_H
#define W25Q64_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct
{
    bool (*transfer)(const uint8_t *tx, uint8_t *rx, size_t len);
    void (*select)(bool selected);
    uint32_t (*get_time_ms)(void);
    void (*delay_ms)(uint32_t ms);
} w25q64_ops_t;

typedef struct
{
    w25q64_ops_t ops;
} w25q64_t;

bool w25q64_init(w25q64_t *dev, const w25q64_ops_t *ops);
bool w25q64_read_id(w25q64_t *dev, uint32_t *id);
bool w25q64_sync(w25q64_t *dev);

bool w25q64_erase_sector(w25q64_t *dev, uint32_t address);

bool w25q64_program_page(w25q64_t *dev, uint32_t address,
                         const uint8_t *data, size_t length);

bool w25q64_read(w25q64_t *dev, uint32_t address,
                 uint8_t *data, size_t length);

#endif
