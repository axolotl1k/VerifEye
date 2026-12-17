#include "unity.h"
#include "servo.h"
static uint16_t pulse;
static unsigned calls;

static void capture(uint16_t value)
{
    pulse = value;
    calls++;
}

void reset_servo_tests(void)
{
    pulse = 999U;
    calls = 0U;
}

static void test_servo_measured_calibration_points(void)
{
    servo_t dev = {0};
    TEST_ASSERT_TRUE(servo_init(&dev, capture));
    const uint16_t angles[] = {45U, 90U, 135U};
    const uint16_t expected[] = {1000U, 1500U, 2000U};
    for (unsigned i = 0; i < 3; i++)
    {
        TEST_ASSERT_TRUE(servo_set_angle(&dev, angles[i]));
        TEST_ASSERT_EQUAL_UINT16(expected[i], pulse);
    }
    TEST_ASSERT_EQUAL_UINT(3U, calls);
}

static void test_servo_rounding(void)
{
    servo_t dev = {0};
    servo_init(&dev, capture);
    TEST_ASSERT_TRUE(servo_set_angle(&dev, 0U));
    TEST_ASSERT_EQUAL_UINT16(500U, pulse);
    TEST_ASSERT_TRUE(servo_set_angle(&dev, 35U));
    TEST_ASSERT_EQUAL_UINT16(889U, pulse);
    TEST_ASSERT_TRUE(servo_set_angle(&dev, 120U));
    TEST_ASSERT_EQUAL_UINT16(1833U, pulse);
    TEST_ASSERT_TRUE(servo_set_angle(&dev, 46U));
    TEST_ASSERT_EQUAL_UINT16(1011U, pulse);
    TEST_ASSERT_TRUE(servo_set_angle(&dev, 134U));
    TEST_ASSERT_EQUAL_UINT16(1989U, pulse);
}

static void test_servo_rejects_out_of_range_angles_without_output(void)
{
    servo_t dev = {0};
    servo_init(&dev, capture);
    const uint16_t invalid[] = {136U, 180U, UINT16_MAX};
    for (unsigned i = 0; i < 3; i++)
        TEST_ASSERT_FALSE(servo_set_angle(&dev, invalid[i]));
    TEST_ASSERT_EQUAL_UINT(0U, calls);
}

static void test_servo_invalid_arguments(void)
{
    servo_t dev = {0};
    TEST_ASSERT_FALSE(servo_init(NULL, capture));
    TEST_ASSERT_FALSE(servo_init(&dev, NULL));
    TEST_ASSERT_FALSE(servo_set_angle(NULL, 90U));
    TEST_ASSERT_FALSE(servo_set_angle(&dev, 90U));
    TEST_ASSERT_EQUAL_UINT(0U, calls);
}

void run_servo_tests(void)
{
    RUN_TEST(test_servo_measured_calibration_points);
    RUN_TEST(test_servo_rounding);
    RUN_TEST(test_servo_rejects_out_of_range_angles_without_output);
    RUN_TEST(test_servo_invalid_arguments);
}
