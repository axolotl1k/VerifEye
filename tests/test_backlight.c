#include "unity.h"
#include "backlight.h"
static uint32_t pulse;
static unsigned calls;

static void capture(uint32_t value)
{
    pulse = value;
    calls++;
}

void reset_backlight_tests(void)
{
    pulse = 999U;
    calls = 0U;
}

static void test_backlight_init_switches_output_off(void)
{
    backlight_t dev = {0};
    TEST_ASSERT_TRUE(backlight_init(&dev, capture, 1001U));
    TEST_ASSERT_EQUAL_UINT32(0U, pulse);
}

static void test_backlight_percentages_and_rounding(void)
{
    backlight_t dev = {0};
    backlight_init(&dev, capture, 1001U);
    const uint8_t inputs[] = {0U, 1U, 25U, 50U, 75U, 100U};
    const uint32_t expected[] = {0U, 10U, 250U, 501U, 751U, 1001U};
    for (unsigned i = 0; i < 6; i++)
    {
        TEST_ASSERT_TRUE(backlight_set_percent(&dev, inputs[i]));
        TEST_ASSERT_EQUAL_UINT32(expected[i], pulse);
    }
}

static void test_backlight_period_boundaries(void)
{
    backlight_t dev = {0};
    TEST_ASSERT_TRUE(backlight_init(&dev, capture, 1U));
    TEST_ASSERT_TRUE(backlight_set_percent(&dev, 50U));
    TEST_ASSERT_EQUAL_UINT32(1U, pulse);
    TEST_ASSERT_TRUE(backlight_init(&dev, capture, 65535U));
    TEST_ASSERT_TRUE(backlight_set_percent(&dev, 100U));
    TEST_ASSERT_EQUAL_UINT32(65535U, pulse);
}

static void test_backlight_invalid_init(void)
{
    backlight_t dev = {0};
    TEST_ASSERT_FALSE(backlight_init(NULL, capture, 1000U));
    TEST_ASSERT_FALSE(backlight_init(&dev, NULL, 1000U));
    TEST_ASSERT_FALSE(backlight_init(&dev, capture, 0U));
    TEST_ASSERT_FALSE(backlight_init(&dev, capture, 65536U));
    TEST_ASSERT_EQUAL_UINT(0U, calls);
}

static void test_backlight_invalid_set_preserves_output(void)
{
    backlight_t dev = {0};
    TEST_ASSERT_FALSE(backlight_set_percent(NULL, 25U));
    TEST_ASSERT_FALSE(backlight_set_percent(&dev, 25U));
    dev.set_pulse = capture;
    TEST_ASSERT_FALSE(backlight_set_percent(&dev, 25U));
    dev.period_ticks = 65536U;
    TEST_ASSERT_FALSE(backlight_set_percent(&dev, 25U));
    backlight_init(&dev, capture, 1001U);
    calls = 0U;
    TEST_ASSERT_FALSE(backlight_set_percent(&dev, 101U));
    TEST_ASSERT_FALSE(backlight_set_percent(&dev, 255U));
    TEST_ASSERT_EQUAL_UINT(0U, calls);
    TEST_ASSERT_EQUAL_UINT32(0U, pulse);
}

void run_backlight_tests(void)
{
    RUN_TEST(test_backlight_init_switches_output_off);
    RUN_TEST(test_backlight_percentages_and_rounding);
    RUN_TEST(test_backlight_period_boundaries);
    RUN_TEST(test_backlight_invalid_init);
    RUN_TEST(test_backlight_invalid_set_preserves_output);
}
