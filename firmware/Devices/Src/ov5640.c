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
    dev->diagnostic = (ov5640_diagnostic_t){0};
    dev->configured = false;

    return true;
}

typedef struct { uint16_t reg; uint8_t value; } register_value_t;

/* Copyright (c) 2019-2020 STMicroelectronics. BSD-3-Clause.
 * Source revision and license: ../LICENSE.ov5640-ST.md. */
static const register_value_t common_settings[] = {
#include "ov5640_common.inc"
};

static bool valid_device(const ov5640_t *dev)
{
    return dev != NULL && dev->ops.write_reg != NULL &&
           dev->ops.read_reg != NULL && dev->ops.delay_ms != NULL;
}

static bool write_checked(ov5640_t *dev, uint16_t reg, uint8_t value)
{
    if (!dev->ops.write_reg(reg, value))
    {
        dev->diagnostic.error = OV5640_ERROR_WRITE;
        dev->diagnostic.reg = reg;
        dev->diagnostic.expected = value;
        return false;
    }
    return true;
}

static bool read_checked(ov5640_t *dev, uint16_t reg, uint8_t *value)
{
    if (!dev->ops.read_reg(reg, value))
    {
        dev->diagnostic.error = OV5640_ERROR_READ;
        dev->diagnostic.reg = reg;
        return false;
    }
    return true;
}

static bool verify(ov5640_t *dev, uint16_t reg, uint8_t expected)
{
    uint8_t value;
    if (!read_checked(dev, reg, &value)) return false;
    if (value != expected)
    {
        dev->diagnostic.error = OV5640_ERROR_VERIFY;
        dev->diagnostic.reg = reg;
        dev->diagnostic.expected = expected;
        dev->diagnostic.observed = value;
        return false;
    }
    return true;
}

static bool set_bars(ov5640_t *dev, bool enabled)
{
    /* From ST OV5640_ColorbarModeConfig: standard eight sensor bars. */
    return write_checked(dev, 0x5584U, enabled ? 0x40U : 0x10U) &&
           write_checked(dev, 0x503DU, enabled ? 0x80U : 0x00U) &&
           verify(dev, 0x503DU, enabled ? 0x80U : 0x00U);
}

bool ov5640_set_color_bars(ov5640_t *dev, bool enabled)
{
    if (!valid_device(dev) || !dev->configured) return false;
    dev->diagnostic = (ov5640_diagnostic_t){0};
    if (!set_bars(dev, enabled))
    {
        dev->configured = false; /* Partial mode writes require reconfiguration. */
        return false;
    }
    dev->ops.delay_ms(300U); /* Startup/diagnostic mode settling, never capture. */
    return true;
}

static const register_value_t mode[] = {
    /* ST OV5640_EnableDVPMode, with the module's onboard 24 MHz source. */
    {0x3017U, 0xFFU}, {0x3018U, 0xF3U}, {0x302EU, 0x00U},
    {0x471CU, 0x50U}, {0x300EU, 0x58U},
    {0x3034U, 0x18U}, {0x3035U, 0x41U}, {0x3036U, 0x60U},
    {0x3037U, 0x13U}, {0x3108U, 0x01U},
    /* ST QVGA scaler output size; common binning/crop/HTS/VTS retained. */
    {0x3808U, 0x01U}, {0x3809U, 0x40U},
    {0x380AU, 0x00U}, {0x380BU, 0xF0U},
    /* ST RGB565 (LE) and parallel hardware sync, no JPEG or CCIR656. */
    {0x4300U, 0x6FU}, {0x501FU, 0x01U}, {0x4730U, 0x00U},
    {0x4740U, 0x22U}, {0x4745U, 0x00U}
};

#define ARRAY_COUNT(values) (sizeof(values) / sizeof((values)[0]))

bool ov5640_config_step(size_t index, bool color_bars, ov5640_config_step_t *step)
{
    static const ov5640_config_step_t preamble[] = {
        {OV5640_CONFIG_ID_HIGH, OV5640_REG_CHIP_ID_HIGH, 0U},
        {OV5640_CONFIG_ID_LOW, OV5640_REG_CHIP_ID_LOW, 0U},
        {OV5640_CONFIG_WRITE, 0x3103U, 0x11U},
        {OV5640_CONFIG_WRITE, 0x3008U, 0x82U},
        {OV5640_CONFIG_DELAY, 5U, 0U},
        {OV5640_CONFIG_WRITE, 0x3008U, 0x42U},
        {OV5640_CONFIG_WRITE, 0x3103U, 0x03U},
    };
    if (index < ARRAY_COUNT(preamble)) {
        *step = preamble[index];
        return true;
    }
    index -= ARRAY_COUNT(preamble);
    if (index < ARRAY_COUNT(common_settings)) {
        *step = (ov5640_config_step_t){OV5640_CONFIG_WRITE, common_settings[index].reg,
                                       common_settings[index].value};
        return true;
    }
    index -= ARRAY_COUNT(common_settings);
    if (index < ARRAY_COUNT(mode)) {
        *step = (ov5640_config_step_t){OV5640_CONFIG_WRITE, mode[index].reg, mode[index].value};
        return true;
    }
    index -= ARRAY_COUNT(mode);
    const ov5640_config_step_t output[] = {
        {OV5640_CONFIG_WRITE, 0x5584U, color_bars ? 0x40U : 0x10U},
        {OV5640_CONFIG_WRITE, 0x503DU, color_bars ? 0x80U : 0x00U},
        {OV5640_CONFIG_VERIFY, 0x503DU, color_bars ? 0x80U : 0x00U},
        {OV5640_CONFIG_WRITE, 0x3008U, 0x02U},
        {OV5640_CONFIG_DELAY, 300U, 0U},
    };
    if (index < ARRAY_COUNT(output)) {
        *step = output[index];
        return true;
    }
    index -= ARRAY_COUNT(output);
    if (index < ARRAY_COUNT(mode)) {
        *step = (ov5640_config_step_t){OV5640_CONFIG_VERIFY, mode[index].reg, mode[index].value};
        return true;
    }
    if (index == ARRAY_COUNT(mode)) {
        *step = (ov5640_config_step_t){OV5640_CONFIG_VERIFY, 0x3008U, 0x02U};
        return true;
    }
    return false;
}

bool ov5640_config_result(ov5640_t *dev, const ov5640_config_step_t *step,
                          bool completed, uint8_t observed)
{
    ov5640_diagnostic_t *diagnostic = &dev->diagnostic;
    diagnostic->reg = step->reg;
    if (!completed) {
        diagnostic->error = step->kind == OV5640_CONFIG_WRITE ? OV5640_ERROR_WRITE : OV5640_ERROR_READ;
        if (step->kind == OV5640_CONFIG_WRITE) { diagnostic->expected = step->value; }
        return false;
    }
    switch (step->kind) {
    case OV5640_CONFIG_ID_HIGH:
        diagnostic->chip_id = (uint16_t)observed << 8U;
        break;
    case OV5640_CONFIG_ID_LOW:
        diagnostic->chip_id |= observed;
        if (diagnostic->chip_id != OV5640_CHIP_ID) {
            diagnostic->error = OV5640_ERROR_CHIP_ID;
            diagnostic->reg = OV5640_REG_CHIP_ID_HIGH;
            return false;
        }
        break;
    case OV5640_CONFIG_VERIFY:
        if (observed != step->value) {
            diagnostic->error = OV5640_ERROR_VERIFY;
            diagnostic->expected = step->value;
            diagnostic->observed = observed;
            return false;
        }
        break;
    default:
        break;
    }
    diagnostic->reg = 0U;
    return true;
}

bool ov5640_configure_rgb565_320x240(ov5640_t *dev, bool color_bars)
{
    if (!valid_device(dev)) { return false; }
    dev->configured = false;
    dev->diagnostic = (ov5640_diagnostic_t){0};
    ov5640_config_step_t step;
    for (size_t index = 0U; ov5640_config_step(index, color_bars, &step); ++index) {
        uint8_t value = 0U;
        bool completed = true;
        if (step.kind == OV5640_CONFIG_DELAY) {
            dev->ops.delay_ms(step.reg);
        } else if (step.kind == OV5640_CONFIG_WRITE) {
            completed = dev->ops.write_reg(step.reg, step.value);
        } else {
            completed = dev->ops.read_reg(step.reg, &value);
        }
        if (!ov5640_config_result(dev, &step, completed, value)) { return false; }
    }
    dev->configured = true;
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
