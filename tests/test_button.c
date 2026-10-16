#include "unity.h"
#include "button.h"

static void test_button_press_requires_full_debounce(void)
{
    button_t b;
    button_init(&b, false, 0U, 30U);
    TEST_ASSERT_FALSE(button_update(&b, true, 100U));
    TEST_ASSERT_FALSE(button_update(&b, true, 129U));
    TEST_ASSERT_TRUE(button_update(&b, true, 130U));
}

static void test_button_bounce_restarts_interval(void)
{
    button_t b;
    button_init(&b, false, 0U, 30U);
    TEST_ASSERT_FALSE(button_update(&b, true, 10U));
    TEST_ASSERT_FALSE(button_update(&b, false, 20U));
    TEST_ASSERT_FALSE(button_update(&b, true, 25U));
    TEST_ASSERT_FALSE(button_update(&b, true, 54U));
    TEST_ASSERT_TRUE(button_update(&b, true, 55U));
}

static void test_button_hold_release_and_second_press(void)
{
    button_t b;
    button_init(&b, false, 0U, 30U);
    button_update(&b, true, 10U);
    TEST_ASSERT_TRUE(button_update(&b, true, 40U));
    TEST_ASSERT_FALSE(button_update(&b, true, 3000U));
    TEST_ASSERT_FALSE(button_update(&b, false, 3010U));
    TEST_ASSERT_FALSE(button_update(&b, false, 3040U));
    TEST_ASSERT_FALSE(button_update(&b, true, 3050U));
    TEST_ASSERT_TRUE(button_update(&b, true, 3080U));
}

static void test_button_initially_held_is_not_new_press(void)
{
    button_t b;
    button_init(&b, true, 10U, 30U);
    TEST_ASSERT_FALSE(button_update(&b, true, 100U));
}

static void test_button_short_pulse_is_ignored(void)
{
    button_t b;
    button_init(&b, false, 0U, 30U);
    TEST_ASSERT_FALSE(button_update(&b, true, 10U));
    TEST_ASSERT_FALSE(button_update(&b, false, 39U));
    TEST_ASSERT_FALSE(button_update(&b, false, 100U));
}

static void test_button_clock_wraparound(void)
{
    button_t b;
    button_init(&b, false, UINT32_MAX - 30U, 30U);
    TEST_ASSERT_FALSE(button_update(&b, true, UINT32_MAX - 10U));
    TEST_ASSERT_FALSE(button_update(&b, true, 18U));
    TEST_ASSERT_TRUE(button_update(&b, true, 19U));
}

static void test_buttons_are_independent(void)
{
    button_t a, b;
    button_init(&a, false, 0U, 30U);
    button_init(&b, false, 0U, 30U);
    button_update(&a, true, 10U);
    TEST_ASSERT_FALSE(button_update(&b, false, 40U));
    TEST_ASSERT_TRUE(button_update(&a, true, 40U));
}

void run_button_tests(void)
{
    RUN_TEST(test_button_press_requires_full_debounce);
    RUN_TEST(test_button_bounce_restarts_interval);
    RUN_TEST(test_button_hold_release_and_second_press);
    RUN_TEST(test_button_initially_held_is_not_new_press);
    RUN_TEST(test_button_short_pulse_is_ignored);
    RUN_TEST(test_button_clock_wraparound);
    RUN_TEST(test_buttons_are_independent);
}
