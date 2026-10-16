#include "ov5640.h"

#include <stddef.h>

bool ov5640_init(ov5640_t *dev, const ov5640_ops_t *ops)
{
    if (dev == NULL || ops == NULL ||
        ops->write_reg == NULL ||
        ops->read_reg == NULL ||
        ops->delay_ms == NULL)
    {
        return false;
    }

    dev->ops = *ops;

    return true;
}

bool ov5640_read_id(ov5640_t *dev, uint16_t *id)
{
    if (dev == NULL || id == NULL || dev->ops.read_reg == NULL)
    {
        return false;
    }

    uint8_t high = 0U;
    uint8_t low = 0U;

    if (!dev->ops.read_reg(OV5640_REG_CHIP_ID_HIGH, &high))
    {
        return false;
    }

    if (!dev->ops.read_reg(OV5640_REG_CHIP_ID_LOW, &low))
    {
        return false;
    }

    *id = ((uint16_t)high << 8) | (uint16_t)low;

    return true;
}