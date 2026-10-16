#include "platform_camera.h"

#include "main.h"
#include "i2c.h"

#define OV5640_I2C_ADDR_HAL (OV5640_SCCB_ADDR_7BIT << 1)

void platform_camera_power_on(void)
{
    HAL_GPIO_WritePin(CAM_PWDN_GPIO_Port,
                      CAM_PWDN_Pin,
                      GPIO_PIN_RESET);
    HAL_Delay(10U);

    HAL_GPIO_WritePin(CAM_RESET_GPIO_Port,
                      CAM_RESET_Pin,
                      GPIO_PIN_RESET);
    HAL_Delay(20U);

    HAL_GPIO_WritePin(CAM_RESET_GPIO_Port,
                      CAM_RESET_Pin,
                      GPIO_PIN_SET);
    HAL_Delay(30U);
}

static bool platform_i2c_write(uint16_t reg, uint8_t value)
{
    return HAL_I2C_Mem_Write(
        &hi2c1,
        OV5640_I2C_ADDR_HAL,
        reg,
        I2C_MEMADD_SIZE_16BIT,
        &value,
        1U,
        100U
    ) == HAL_OK;
}

static bool platform_i2c_read(uint16_t reg, uint8_t *value)
{
    if (value == NULL)
    {
        return false;
    }

    return HAL_I2C_Mem_Read(
        &hi2c1,
        OV5640_I2C_ADDR_HAL,
        reg,
        I2C_MEMADD_SIZE_16BIT,
        value,
        1U,
        100U
    ) == HAL_OK;
}

static void platform_delay(uint32_t ms)
{
    HAL_Delay(ms);
}

static const ov5640_ops_t camera_ops = {
    .write_reg = platform_i2c_write,
    .read_reg = platform_i2c_read,
    .delay_ms = platform_delay
};

const ov5640_ops_t *platform_camera_get_ops(void)
{
    return &camera_ops;
}