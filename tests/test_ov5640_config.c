#include "unity.h"
#include "camera_sensor_fake.h"
#include <string.h>

static ov5640_t sensor;
void setUp(void)
{
    camera_sensor_fake_reset();
    TEST_ASSERT_TRUE(ov5640_init(&sensor, camera_sensor_fake_ops()));
}
void tearDown(void) { }

static void test_scene_format_clock_and_sync_readback(void)
{
    TEST_ASSERT_TRUE(ov5640_configure_rgb565_320x240(&sensor, false));
    TEST_ASSERT_TRUE(sensor.configured);
    TEST_ASSERT_EQUAL_HEX8(0x6f, camera_sensor_fake.registers[0x4300]);
    TEST_ASSERT_EQUAL_HEX8(0x01, camera_sensor_fake.registers[0x501f]);
    TEST_ASSERT_EQUAL_HEX8(0x01, camera_sensor_fake.registers[0x3808]);
    TEST_ASSERT_EQUAL_HEX8(0x40, camera_sensor_fake.registers[0x3809]);
    TEST_ASSERT_EQUAL_HEX8(0x00, camera_sensor_fake.registers[0x380a]);
    TEST_ASSERT_EQUAL_HEX8(0xf0, camera_sensor_fake.registers[0x380b]);
    TEST_ASSERT_EQUAL_HEX8(0x22, camera_sensor_fake.registers[0x4740]);
    TEST_ASSERT_EQUAL_HEX8(0xff, camera_sensor_fake.registers[0x3017]);
    TEST_ASSERT_EQUAL_HEX8(0xf3, camera_sensor_fake.registers[0x3018]);
    TEST_ASSERT_EQUAL_HEX8(0x41, camera_sensor_fake.registers[0x3035]);
    TEST_ASSERT_EQUAL_HEX8(0x60, camera_sensor_fake.registers[0x3036]);
    TEST_ASSERT_EQUAL_HEX8(0x13, camera_sensor_fake.registers[0x3037]);
    TEST_ASSERT_EQUAL_HEX8(0, camera_sensor_fake.registers[0x503d]);
    TEST_ASSERT_EQUAL_HEX8(2, camera_sensor_fake.registers[0x3008]);
    TEST_ASSERT_EQUAL_UINT32(305, camera_sensor_fake.delay_ms);
    TEST_ASSERT_EQUAL(OV5640_ERROR_NONE, sensor.diagnostic.error);
}

static void test_every_write_failure_stops_at_exact_register(void)
{
    TEST_ASSERT_TRUE(ov5640_configure_rgb565_320x240(&sensor, false));
    unsigned count = camera_sensor_fake.writes;
    uint16_t regs[512];
    uint8_t values[512];
    memcpy(regs, camera_sensor_fake.write_regs, sizeof(regs));
    memcpy(values, camera_sensor_fake.write_values, sizeof(values));
    TEST_ASSERT_GREATER_THAN(240, count);
    for (unsigned i = 1; i <= count; ++i)
    {
        camera_sensor_fake_reset();
        camera_sensor_fake.fail_write = i;
        TEST_ASSERT_FALSE(ov5640_configure_rgb565_320x240(&sensor, false));
        TEST_ASSERT_FALSE(sensor.configured);
        TEST_ASSERT_EQUAL_UINT(i, camera_sensor_fake.writes);
        TEST_ASSERT_EQUAL(OV5640_ERROR_WRITE, sensor.diagnostic.error);
        TEST_ASSERT_EQUAL_HEX16(regs[i - 1], sensor.diagnostic.reg);
        TEST_ASSERT_EQUAL_HEX8(values[i - 1], sensor.diagnostic.expected);
    }
}

static void test_every_read_failure_and_readback_mismatch(void)
{
    TEST_ASSERT_TRUE(ov5640_configure_rgb565_320x240(&sensor, false));
    unsigned count = camera_sensor_fake.reads;
    uint16_t regs[512];
    memcpy(regs, camera_sensor_fake.read_regs, sizeof(regs));
    for (unsigned i = 1; i <= count; ++i)
    {
        camera_sensor_fake_reset();
        camera_sensor_fake.fail_read = i;
        TEST_ASSERT_FALSE(ov5640_configure_rgb565_320x240(&sensor, false));
        TEST_ASSERT_EQUAL(OV5640_ERROR_READ, sensor.diagnostic.error);
        TEST_ASSERT_EQUAL_HEX16(regs[i - 1], sensor.diagnostic.reg);
        TEST_ASSERT_EQUAL_UINT(i, camera_sensor_fake.reads);
    }
    for (unsigned i = 2; i < count; ++i)
    {
        camera_sensor_fake_reset();
        camera_sensor_fake.mismatch = true;
        camera_sensor_fake.mismatch_reg = regs[i];
        TEST_ASSERT_FALSE(ov5640_configure_rgb565_320x240(&sensor, false));
        TEST_ASSERT_EQUAL(OV5640_ERROR_VERIFY, sensor.diagnostic.error);
        TEST_ASSERT_EQUAL_HEX16(regs[i], sensor.diagnostic.reg);
        TEST_ASSERT_NOT_EQUAL(sensor.diagnostic.expected, sensor.diagnostic.observed);
    }
}

static void test_wrong_id_and_invalid_device_never_configure(void)
{
    camera_sensor_fake.registers[0x300a] = 0x12;
    TEST_ASSERT_FALSE(ov5640_configure_rgb565_320x240(&sensor, false));
    TEST_ASSERT_EQUAL(OV5640_ERROR_CHIP_ID, sensor.diagnostic.error);
    TEST_ASSERT_EQUAL_HEX16(0x1240, sensor.diagnostic.chip_id);
    TEST_ASSERT_EQUAL_UINT(0, camera_sensor_fake.writes);
    TEST_ASSERT_FALSE(ov5640_configure_rgb565_320x240(NULL, false));
    TEST_ASSERT_FALSE(ov5640_set_color_bars(NULL, true));
    TEST_ASSERT_FALSE(ov5640_set_color_bars(&sensor, true));
    ov5640_t invalid = {0};
    TEST_ASSERT_FALSE(ov5640_configure_rgb565_320x240(&invalid, false));
    invalid.ops.write_reg = sensor.ops.write_reg;
    TEST_ASSERT_FALSE(ov5640_configure_rgb565_320x240(&invalid, false));
    invalid.ops.read_reg = sensor.ops.read_reg;
    TEST_ASSERT_FALSE(ov5640_configure_rgb565_320x240(&invalid, false));
}

static void test_bars_can_be_selected_and_disabled_and_failures_invalidate_mode(void)
{
    TEST_ASSERT_TRUE(ov5640_configure_rgb565_320x240(&sensor, true));
    TEST_ASSERT_EQUAL_HEX8(0x80, camera_sensor_fake.registers[0x503d]);
    TEST_ASSERT_TRUE(ov5640_set_color_bars(&sensor, false));
    TEST_ASSERT_EQUAL_HEX8(0, camera_sensor_fake.registers[0x503d]);
    TEST_ASSERT_TRUE(ov5640_set_color_bars(&sensor, true));
    for (unsigned write = 1; write <= 2; ++write)
    {
        camera_sensor_fake.fail_write = camera_sensor_fake.writes + write;
        TEST_ASSERT_FALSE(ov5640_set_color_bars(&sensor, true));
        TEST_ASSERT_FALSE(sensor.configured);
        camera_sensor_fake.fail_write = 0;
        TEST_ASSERT_TRUE(ov5640_configure_rgb565_320x240(&sensor, false));
    }
    camera_sensor_fake.fail_read = camera_sensor_fake.reads + 1;
    TEST_ASSERT_FALSE(ov5640_set_color_bars(&sensor, false));
    TEST_ASSERT_EQUAL(OV5640_ERROR_READ, sensor.diagnostic.error);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_scene_format_clock_and_sync_readback);
    RUN_TEST(test_every_write_failure_stops_at_exact_register);
    RUN_TEST(test_every_read_failure_and_readback_mismatch);
    RUN_TEST(test_wrong_id_and_invalid_device_never_configure);
    RUN_TEST(test_bars_can_be_selected_and_disabled_and_failures_invalidate_mode);
    return UNITY_END();
}
