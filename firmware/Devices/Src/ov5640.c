#include "ov5640.h"

bool ov5640_init(ov5640_t *dev, const ov5640_ops_t *ops)
{
    if (!dev || !ops || !ops->write_reg || !ops->read_reg || !ops->delay_ms) {
        return false;
    }
    dev->ops = *ops;
    return true;
}

bool ov5640_read_id(ov5640_t *dev, uint16_t *id)
{
    if (!dev || !id) return false;

    uint8_t high = 0;
    uint8_t low = 0;

    if (!dev->ops.read_reg(OV5640_REG_CHIP_ID_HIGH, &high)) {
        return false;
    }
    if (!dev->ops.read_reg(OV5640_REG_CHIP_ID_LOW, &low)) {
        return false;
    }

    *id = ((uint16_t)high << 8) | low;
    return true;
}
