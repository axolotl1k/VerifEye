#include "camera_sensor_fake.h"
#include <string.h>

camera_sensor_fake_t camera_sensor_fake;

static bool write_reg(uint16_t reg, uint8_t value)
{
    unsigned index = camera_sensor_fake.writes++;
    if (index < 512U)
    {
        camera_sensor_fake.write_regs[index] = reg;
        camera_sensor_fake.write_values[index] = value;
    }
    if (camera_sensor_fake.writes == camera_sensor_fake.fail_write) return false;
    camera_sensor_fake.registers[reg] = value;
    return true;
}

static bool read_reg(uint16_t reg, uint8_t *value)
{
    unsigned index = camera_sensor_fake.reads++;
    if (index < 512U) camera_sensor_fake.read_regs[index] = reg;
    if (camera_sensor_fake.reads == camera_sensor_fake.fail_read) return false;
    *value = camera_sensor_fake.registers[reg];
    if (camera_sensor_fake.mismatch && reg == camera_sensor_fake.mismatch_reg) *value ^= 1U;
    return true;
}

static void delay(uint32_t ms) { camera_sensor_fake.delay_ms += ms; }

void camera_sensor_fake_reset(void)
{
    memset(&camera_sensor_fake, 0, sizeof(camera_sensor_fake));
    camera_sensor_fake.registers[0x300AU] = 0x56U;
    camera_sensor_fake.registers[0x300BU] = 0x40U;
}

const ov5640_ops_t *camera_sensor_fake_ops(void)
{
    static const ov5640_ops_t ops = {write_reg, read_reg, delay};
    return &ops;
}
