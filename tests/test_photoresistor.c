#include "unity.h"
#include "photoresistor.h"
static uint16_t input;
static bool read_ok;
static unsigned calls;

static bool read_fake(uint16_t* value)
{
    calls++;
    if (!read_ok) return false;
    *value = input;
    return true;
}

void reset_photoresistor_tests(void)
{
    input = 0U;
    read_ok = true;
    calls = 0U;
}

static void test_photoresistor_reference_conversion(void)
{
    photoresistor_t dev = {0};
    TEST_ASSERT_TRUE(photoresistor_init(&dev, read_fake, 3300U));
    const uint16_t samples[] = {0U, 2048U, 2620U, 4095U};
    const uint16_t expected[] = {0U, 1650U, 2111U, 3300U};
    for (unsigned i = 0; i < 4; i++)
    {
        uint16_t raw = 999U, mv = 999U;
        input = samples[i];
        TEST_ASSERT_TRUE(photoresistor_read(&dev, &raw, &mv));
        TEST_ASSERT_EQUAL_UINT16(samples[i], raw);
        TEST_ASSERT_EQUAL_UINT16(expected[i], mv);
    }
}

static void test_photoresistor_configurable_reference(void)
{
    photoresistor_t dev = {0};
    uint16_t raw, mv;
    photoresistor_init(&dev, read_fake, 3250U);
    input = 4095U;
    TEST_ASSERT_TRUE(photoresistor_read(&dev, &raw, &mv));
    TEST_ASSERT_EQUAL_UINT16(3250U, mv);
}

static void test_photoresistor_read_failure_preserves_outputs(void)
{
    photoresistor_t dev = {0};
    uint16_t raw = 123U, mv = 456U;
    photoresistor_init(&dev, read_fake, 3300U);
    read_ok = false;
    TEST_ASSERT_FALSE(photoresistor_read(&dev, &raw, &mv));
    TEST_ASSERT_EQUAL_UINT16(123U, raw);
    TEST_ASSERT_EQUAL_UINT16(456U, mv);
}

static void test_photoresistor_out_of_range_preserves_outputs(void)
{
    photoresistor_t dev = {0};
    uint16_t raw = 123U, mv = 456U;
    photoresistor_init(&dev, read_fake, 3300U);
    input = 4096U;
    TEST_ASSERT_FALSE(photoresistor_read(&dev, &raw, &mv));
    TEST_ASSERT_EQUAL_UINT16(123U, raw);
    TEST_ASSERT_EQUAL_UINT16(456U, mv);
}

static void test_photoresistor_invalid_arguments(void)
{
    photoresistor_t dev = {0};
    uint16_t raw, mv;
    TEST_ASSERT_FALSE(photoresistor_init(NULL, read_fake, 3300U));
    TEST_ASSERT_FALSE(photoresistor_init(&dev, NULL, 3300U));
    TEST_ASSERT_FALSE(photoresistor_init(&dev, read_fake, 0U));
    TEST_ASSERT_FALSE(photoresistor_read(NULL, &raw, &mv));
    TEST_ASSERT_FALSE(photoresistor_read(&dev, &raw, &mv));
    photoresistor_init(&dev, read_fake, 3300U);
    TEST_ASSERT_FALSE(photoresistor_read(&dev, NULL, &mv));
    TEST_ASSERT_FALSE(photoresistor_read(&dev, &raw, NULL));
    TEST_ASSERT_EQUAL_UINT(0U, calls);
}

void run_photoresistor_tests(void)
{
    RUN_TEST(test_photoresistor_reference_conversion);
    RUN_TEST(test_photoresistor_configurable_reference);
    RUN_TEST(test_photoresistor_read_failure_preserves_outputs);
    RUN_TEST(test_photoresistor_out_of_range_preserves_outputs);
    RUN_TEST(test_photoresistor_invalid_arguments);
}
