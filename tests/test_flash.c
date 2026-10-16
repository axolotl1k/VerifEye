#include "unity.h"
#include "w25q64.h"
#include "fake_flash.h"
void reset_flash_tests(void) { fake_flash_reset(); }

static w25q64_t device(void)
{
    w25q64_t dev = {0};
    TEST_ASSERT_TRUE(w25q64_init(&dev, fake_flash_ops()));
    return dev;
}

static void check_cs(void)
{
    TEST_ASSERT_FALSE(fake_selected);
    TEST_ASSERT_FALSE(fake_selection_error);
}

static void test_flash_jedec_id_and_unexpected_id(void)
{
    w25q64_t dev = device();
    uint32_t id = 0;
    TEST_ASSERT_TRUE(w25q64_read_id(&dev, &id));
    TEST_ASSERT_EQUAL_HEX32(0xEF4017U, id);
    TEST_ASSERT_EQUAL_HEX8(0x9FU, fake_frames[0].bytes[0]);
    TEST_ASSERT_EQUAL_UINT(4U, fake_frames[0].length);
    fake_jedec_id = 0xFFFFFFU;
    TEST_ASSERT_TRUE(w25q64_read_id(&dev, &id));
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFU, id);
    TEST_ASSERT_NOT_EQUAL(0xEF4017U, id);
    check_cs();
}

static void test_flash_write_enable_precedes_erase_and_program(void)
{
    w25q64_t dev = device();
    const uint8_t bytes[] = {0xDE, 0xAD, 0xBE, 0xEF, 1, 2, 3, 4};
    TEST_ASSERT_TRUE(w25q64_erase_sector(&dev, 0x7F0000U));
    const uint8_t erase_header[] = {0x20, 0x7F, 0x00, 0x00};
    TEST_ASSERT_EQUAL_HEX8(0x05, fake_frames[0].bytes[0]);
    TEST_ASSERT_EQUAL_HEX8(0x06, fake_frames[1].bytes[0]);
    TEST_ASSERT_EQUAL_HEX8(0x05, fake_frames[2].bytes[0]);
    TEST_ASSERT_EQUAL_UINT(4U, fake_frames[3].length);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(erase_header, fake_frames[3].bytes, 4U);
    unsigned begin = fake_frame_count;
    TEST_ASSERT_TRUE(w25q64_program_page(&dev, 0x7F0000U, bytes, sizeof(bytes)));
    TEST_ASSERT_EQUAL_HEX8(0x06, fake_frames[begin + 1U].bytes[0]);
    TEST_ASSERT_EQUAL_HEX8(0x02, fake_frames[begin + 3U].bytes[0]);
    TEST_ASSERT_EQUAL_UINT(12U, fake_frames[begin + 3U].length);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(bytes, &fake_frames[begin + 3U].bytes[4], 8U);
    uint8_t readback[8] = {0};
    TEST_ASSERT_TRUE(w25q64_read(&dev, 0x7F0000U, readback, sizeof(readback)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(bytes, readback, 8U);
    check_cs();
}

static void test_flash_page_boundary_and_last_memory_address(void)
{
    w25q64_t dev = device();
    uint8_t data[256] = {0};
    TEST_ASSERT_TRUE(w25q64_program_page(&dev, 0x7FFF00U, data, sizeof(data)));
    TEST_ASSERT_TRUE(w25q64_read(&dev, 0x7FFFFFU, data, 1U));
    TEST_ASSERT_TRUE(w25q64_erase_sector(&dev, 0x7FF000U));
    unsigned before = fake_transfer_count;
    TEST_ASSERT_FALSE(w25q64_program_page(&dev, 0xFFU, data, 2U));
    TEST_ASSERT_FALSE(w25q64_program_page(&dev, 0U, data, 257U));
    TEST_ASSERT_FALSE(w25q64_read(&dev, 0x7FFFFFU, data, 2U));
    TEST_ASSERT_FALSE(w25q64_read(&dev, 0x800000U, data, 1U));
    TEST_ASSERT_FALSE(w25q64_read(&dev, UINT32_MAX, data, 1U));
    TEST_ASSERT_FALSE(w25q64_read(&dev, 1U, data, SIZE_MAX));
    TEST_ASSERT_FALSE(w25q64_erase_sector(&dev, 1U));
    TEST_ASSERT_FALSE(w25q64_erase_sector(&dev, 0x800000U));
    TEST_ASSERT_EQUAL_UINT(before, fake_transfer_count);
    check_cs();
}

static void test_flash_invalid_arguments_and_callbacks(void)
{
    w25q64_t dev = {0};
    w25q64_ops_t io = *fake_flash_ops();
    uint32_t id;
    uint8_t b;
    TEST_ASSERT_FALSE(w25q64_init(NULL, &io));
    TEST_ASSERT_FALSE(w25q64_init(&dev, NULL));
    io.transfer = NULL;
    TEST_ASSERT_FALSE(w25q64_init(&dev, &io));
    io = *fake_flash_ops();
    io.select = NULL;
    TEST_ASSERT_FALSE(w25q64_init(&dev, &io));
    io = *fake_flash_ops();
    io.get_time_ms = NULL;
    TEST_ASSERT_FALSE(w25q64_init(&dev, &io));
    io = *fake_flash_ops();
    io.delay_ms = NULL;
    TEST_ASSERT_FALSE(w25q64_init(&dev, &io));
    TEST_ASSERT_FALSE(w25q64_read_id(NULL, &id));
    TEST_ASSERT_FALSE(w25q64_read_id(&dev, &id));
    dev.ops = *fake_flash_ops();
    dev.ops.select = NULL;
    TEST_ASSERT_FALSE(w25q64_read_id(&dev, &id));
    dev.ops = *fake_flash_ops();
    dev.ops.get_time_ms = NULL;
    TEST_ASSERT_FALSE(w25q64_read_id(&dev, &id));
    dev.ops = *fake_flash_ops();
    dev.ops.delay_ms = NULL;
    TEST_ASSERT_FALSE(w25q64_read_id(&dev, &id));
    dev = device();
    TEST_ASSERT_FALSE(w25q64_read_id(&dev, NULL));
    TEST_ASSERT_FALSE(w25q64_erase_sector(NULL, 0U));
    TEST_ASSERT_FALSE(w25q64_program_page(NULL, 0U, &b, 1U));
    TEST_ASSERT_FALSE(w25q64_program_page(&dev, 0U, NULL, 1U));
    TEST_ASSERT_FALSE(w25q64_program_page(&dev, 0U, &b, 0U));
    TEST_ASSERT_FALSE(w25q64_program_page(&dev, 0x800000U, &b, 1U));
    TEST_ASSERT_FALSE(w25q64_read(NULL, 0U, &b, 1U));
    TEST_ASSERT_FALSE(w25q64_read(&dev, 0U, NULL, 1U));
    TEST_ASSERT_FALSE(w25q64_read(&dev, 0U, &b, 0U));
}

static void test_flash_busy_timeout_and_clock_wraparound(void)
{
    w25q64_t dev = device();
    uint8_t b;
    fake_time = UINT32_MAX - 100U;
    fake_force_busy = true;
    TEST_ASSERT_FALSE(w25q64_read(&dev, 0U, &b, 1U));
    TEST_ASSERT_EQUAL_UINT32(1899U, fake_time);
    check_cs();
    fake_flash_reset();
    dev = device();
    fake_force_busy = true;
    TEST_ASSERT_FALSE(w25q64_erase_sector(&dev, 0U));
    fake_flash_reset();
    dev = device();
    fake_force_busy = true;
    TEST_ASSERT_FALSE(w25q64_program_page(&dev, 0U, &b, 1U));
}

static void test_flash_rejected_write_enable_prevents_mutation(void)
{
    w25q64_t dev = device();
    uint8_t b = 1;
    fake_allow_wren = false;
    TEST_ASSERT_FALSE(w25q64_program_page(&dev, 0U, &b, 1U));
    TEST_ASSERT_EQUAL_UINT(3U, fake_frame_count);
    check_cs();
    fake_flash_reset();
    dev = device();
    fake_allow_wren = false;
    TEST_ASSERT_FALSE(w25q64_erase_sector(&dev, 0U));
    check_cs();
}

static void test_flash_spi_failures_release_cs(void)
{
    for (unsigned n = 1U; n <= 7U; n++)
    {
        fake_flash_reset();
        w25q64_t dev = device();
        uint8_t b = 1U;
        fake_fail_on_transfer = n;
        TEST_ASSERT_FALSE(w25q64_program_page(&dev, 0U, &b, 1U));
        check_cs();
    }
    for (unsigned n = 1U; n <= 6U; n++)
    {
        fake_flash_reset();
        w25q64_t dev = device();
        fake_fail_on_transfer = n;
        TEST_ASSERT_FALSE(w25q64_erase_sector(&dev, 0U));
        check_cs();
    }
    for (unsigned n = 1U; n <= 3U; n++)
    {
        fake_flash_reset();
        w25q64_t dev = device();
        uint8_t b;
        fake_fail_on_transfer = n;
        TEST_ASSERT_FALSE(w25q64_read(&dev, 0U, &b, 1U));
        check_cs();
    }
    fake_flash_reset();
    w25q64_t dev = device();
    uint32_t id = 0x123456U;
    fake_fail_on_transfer = 1U;
    TEST_ASSERT_FALSE(w25q64_read_id(&dev, &id));
    TEST_ASSERT_EQUAL_HEX32(0x123456U, id);
    check_cs();
}

void run_flash_tests(void)
{
    RUN_TEST(test_flash_jedec_id_and_unexpected_id);
    RUN_TEST(test_flash_write_enable_precedes_erase_and_program);
    RUN_TEST(test_flash_page_boundary_and_last_memory_address);
    RUN_TEST(test_flash_invalid_arguments_and_callbacks);
    RUN_TEST(test_flash_busy_timeout_and_clock_wraparound);
    RUN_TEST(test_flash_rejected_write_enable_prevents_mutation);
    RUN_TEST(test_flash_spi_failures_release_cs);
}
