#include "platform_camera.h"
#include "main.h"
#include "i2c.h"

#define OV5640_I2C_ADDR_HAL  (OV5640_SCCB_ADDR_7BIT << 1)

void platform_camera_power_on(void)
{
    HAL_GPIO_WritePin(GPIOG, GPIO_PIN_11, GPIO_PIN_RESET);
    HAL_Delay(10);

    HAL_GPIO_WritePin(GPIOG, GPIO_PIN_10, GPIO_PIN_RESET);
    HAL_Delay(20);
    HAL_GPIO_WritePin(GPIOG, GPIO_PIN_10, GPIO_PIN_SET);
    HAL_Delay(30);
}

static bool platform_i2c_write(uint16_t reg, uint8_t val)
{
    HAL_StatusTypeDef res = HAL_I2C_Mem_Write(
        &hi2c1,
        OV5640_I2C_ADDR_HAL,
        reg,
        I2C_MEMADD_SIZE_16BIT,
        &val,
        1,
        100
    );
    return (res == HAL_OK);
}

static bool platform_i2c_read(uint16_t reg, uint8_t *val)
{
    HAL_StatusTypeDef res = HAL_I2C_Mem_Read(
        &hi2c1,
        OV5640_I2C_ADDR_HAL,
        reg,
        I2C_MEMADD_SIZE_16BIT,
        val,
        1,
        100
    );
    return (res == HAL_OK);
}

static void platform_delay(uint32_t ms)
{
    HAL_Delay(ms);
}

static const ov5640_ops_t camera_ops = {
    .write_reg = platform_i2c_write,
    .read_reg  = platform_i2c_read,
    .delay_ms  = platform_delay
};

const ov5640_ops_t *platform_camera_get_ops(void)
{
    return &camera_ops;
}
