#include "w25q64.h"

#define FLASH_CAPACITY       0x800000UL
#define FLASH_SECTOR_SIZE    4096UL
#define FLASH_PAGE_SIZE      256UL

#define CMD_JEDEC_ID          0x9FU
#define CMD_READ_STATUS       0x05U
#define CMD_WRITE_ENABLE      0x06U
#define CMD_SECTOR_ERASE      0x20U
#define CMD_PAGE_PROGRAM      0x02U
#define CMD_READ_DATA         0x03U

#define STATUS_BUSY           0x01U
#define STATUS_WEL            0x02U

#define READY_TIMEOUT_MS      2000U
#define PROGRAM_TIMEOUT_MS    100U

static bool device_valid(const w25q64_t *dev)
{
    return dev != NULL &&
           dev->ops.transfer != NULL &&
           dev->ops.select != NULL &&
           dev->ops.get_time_ms != NULL &&
           dev->ops.delay_ms != NULL;
}

static bool range_valid(uint32_t address, size_t length)
{
    return length > 0U &&
           address < FLASH_CAPACITY &&
           length <= FLASH_CAPACITY - address;
}

static void make_header(uint8_t *header, uint8_t command,
                        uint32_t address)
{
    header[0] = command;
    header[1] = (uint8_t)(address >> 16);
    header[2] = (uint8_t)(address >> 8);
    header[3] = (uint8_t)address;
}

static bool read_status(w25q64_t *dev, uint8_t *status)
{
    const uint8_t tx[2] = {CMD_READ_STATUS, 0xFFU};
    uint8_t rx[2] = {0};

    dev->ops.select(true);
    const bool ok = dev->ops.transfer(tx, rx, sizeof(tx));
    dev->ops.select(false);

    if (ok)
    {
        *status = rx[1];
    }

    return ok;
}

static bool wait_ready(w25q64_t *dev, uint32_t timeout_ms)
{
    const uint32_t started_ms = dev->ops.get_time_ms();

    for (;;)
    {
        uint8_t status;

        if (!read_status(dev, &status))
        {
            return false;
        }

        if ((status & STATUS_BUSY) == 0U)
        {
            return true;
        }

        if ((uint32_t)(dev->ops.get_time_ms() - started_ms)
            >= timeout_ms)
        {
            return false;
        }

        dev->ops.delay_ms(1U);
    }
}

static bool write_enable(w25q64_t *dev)
{
    const uint8_t command = CMD_WRITE_ENABLE;

    dev->ops.select(true);
    const bool ok = dev->ops.transfer(&command, NULL, 1U);
    dev->ops.select(false);

    if (!ok)
    {
        return false;
    }

    uint8_t status;

    return read_status(dev, &status) &&
           (status & STATUS_WEL) != 0U;
}

bool w25q64_init(w25q64_t *dev, const w25q64_ops_t *ops)
{
    if (dev == NULL || ops == NULL ||
        ops->transfer == NULL || ops->select == NULL ||
        ops->get_time_ms == NULL || ops->delay_ms == NULL)
    {
        return false;
    }

    dev->ops = *ops;
    dev->ops.select(false);

    return true;
}

bool w25q64_read_id(w25q64_t *dev, uint32_t *id)
{
    if (!device_valid(dev) || id == NULL)
    {
        return false;
    }

    const uint8_t tx[4] = {CMD_JEDEC_ID, 0xFFU, 0xFFU, 0xFFU};
    uint8_t rx[4] = {0};

    dev->ops.select(true);
    const bool ok = dev->ops.transfer(tx, rx, sizeof(tx));
    dev->ops.select(false);

    if (!ok)
    {
        return false;
    }

    *id = ((uint32_t)rx[1] << 16) |
          ((uint32_t)rx[2] << 8) |
          (uint32_t)rx[3];

    return true;
}

bool w25q64_sync(w25q64_t *dev)
{
    return device_valid(dev) && wait_ready(dev, READY_TIMEOUT_MS);
}

bool w25q64_erase_sector(w25q64_t *dev, uint32_t address)
{
    if (!device_valid(dev) ||
        !range_valid(address, FLASH_SECTOR_SIZE) ||
        address % FLASH_SECTOR_SIZE != 0U)
    {
        return false;
    }

    if (!wait_ready(dev, READY_TIMEOUT_MS) || !write_enable(dev))
    {
        return false;
    }

    uint8_t header[4];
    make_header(header, CMD_SECTOR_ERASE, address);

    dev->ops.select(true);
    const bool ok = dev->ops.transfer(header, NULL, sizeof(header));
    dev->ops.select(false);

    return ok && wait_ready(dev, READY_TIMEOUT_MS);
}

bool w25q64_program_page(w25q64_t *dev, uint32_t address,
                         const uint8_t *data, size_t length)
{
    if (!device_valid(dev) || data == NULL ||
        !range_valid(address, length) ||
        length > FLASH_PAGE_SIZE - (address % FLASH_PAGE_SIZE))
    {
        return false;
    }

    if (!wait_ready(dev, READY_TIMEOUT_MS) || !write_enable(dev))
    {
        return false;
    }

    uint8_t header[4];
    make_header(header, CMD_PAGE_PROGRAM, address);

    dev->ops.select(true);

    bool ok = dev->ops.transfer(header, NULL, sizeof(header));

    if (ok)
    {
        ok = dev->ops.transfer(data, NULL, length);
    }

    dev->ops.select(false);

    return ok && wait_ready(dev, PROGRAM_TIMEOUT_MS);
}

bool w25q64_read(w25q64_t *dev, uint32_t address,
                 uint8_t *data, size_t length)
{
    if (!device_valid(dev) || data == NULL ||
        !range_valid(address, length))
    {
        return false;
    }

    if (!wait_ready(dev, READY_TIMEOUT_MS))
    {
        return false;
    }

    uint8_t header[4];
    make_header(header, CMD_READ_DATA, address);

    dev->ops.select(true);

    bool ok = dev->ops.transfer(header, NULL, sizeof(header));

    if (ok)
    {
        ok = dev->ops.transfer(NULL, data, length);
    }

    dev->ops.select(false);

    return ok;
}
