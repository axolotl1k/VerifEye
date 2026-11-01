#include "unity.h"
#include "ov5640.h"
static uint16_t id_value;
static unsigned calls, fail_on;

static bool read_fake(uint16_t reg, uint8_t* value)
{
    calls++;
    TEST_ASSERT_EQUAL_HEX16(calls == 1U ? 0x300AU : 0x300BU, reg);
    if (calls == fail_on) return false;
    *value = calls == 1U ? (uint8_t)(id_value >> 8) : (uint8_t)id_value;
    return true;
}

static bool write_fake(uint16_t reg, uint8_t value)
{
    (void)reg;
    (void)value;
    return true;
}

static void delay_fake(uint32_t ms) { (void)ms; }

void reset_camera_tests(void)
{
    id_value = 0x5640U;
    calls = 0U;
    fail_on = 0U;
}

static ov5640_ops_t ops(void)
{
    return (ov5640_ops_t)
    {
        .write_reg = write_fake, .read_reg = read_fake, .delay_ms = delay_fake
    };
}

static void test_camera_id_register_order_and_byte_order(void)
{
    ov5640_t dev = {0};
    ov5640_ops_t io = ops();
    uint16_t id = 0U;
    TEST_ASSERT_TRUE(ov5640_init(&dev, &io));
    TEST_ASSERT_TRUE(ov5640_read_id(&dev, &id));
    TEST_ASSERT_EQUAL_HEX16(0x5640U, id);
    TEST_ASSERT_EQUAL_UINT(2U, calls);
}

static void test_camera_unexpected_id_is_visible_to_caller(void)
{
    ov5640_t dev = {0};
    ov5640_ops_t io = ops();
    uint16_t id = 0U;
    ov5640_init(&dev, &io);
    id_value = 0x1234U;
    TEST_ASSERT_TRUE(ov5640_read_id(&dev, &id));
    TEST_ASSERT_EQUAL_HEX16(0x1234U, id);
    TEST_ASSERT_NOT_EQUAL(OV5640_CHIP_ID, id);
}

static void test_camera_nack_or_timeout_preserves_id(void)
{
    ov5640_t dev = {0};
    ov5640_ops_t io = ops();
    ov5640_init(&dev, &io);
    for (unsigned i = 1U; i <= 2U; i++)
    {
        uint16_t id = 0xABCDU;
        calls = 0U;
        fail_on = i;
        TEST_ASSERT_FALSE(ov5640_read_id(&dev, &id));
        TEST_ASSERT_EQUAL_HEX16(0xABCDU, id);
        TEST_ASSERT_EQUAL_UINT(i, calls);
    }
}

static void test_camera_invalid_init(void)
{
    ov5640_t dev = {0};
    ov5640_ops_t io = ops();
    TEST_ASSERT_FALSE(ov5640_init(NULL, &io));
    TEST_ASSERT_FALSE(ov5640_init(&dev, NULL));
    io.write_reg = NULL;
    TEST_ASSERT_FALSE(ov5640_init(&dev, &io));
    io = ops();
    io.read_reg = NULL;
    TEST_ASSERT_FALSE(ov5640_init(&dev, &io));
    io = ops();
    io.delay_ms = NULL;
    TEST_ASSERT_FALSE(ov5640_init(&dev, &io));
}

static void test_camera_invalid_read(void)
{
    ov5640_t dev = {0};
    uint16_t id;
    TEST_ASSERT_FALSE(ov5640_read_id(NULL, &id));
    TEST_ASSERT_FALSE(ov5640_read_id(&dev, NULL));
    TEST_ASSERT_FALSE(ov5640_read_id(&dev, &id));
    TEST_ASSERT_EQUAL_UINT(0U, calls);
}

void run_camera_tests(void)
{
    RUN_TEST(test_camera_id_register_order_and_byte_order);
    RUN_TEST(test_camera_unexpected_id_is_visible_to_caller);
    RUN_TEST(test_camera_nack_or_timeout_preserves_id);
    RUN_TEST(test_camera_invalid_init);
    RUN_TEST(test_camera_invalid_read);
}
