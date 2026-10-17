#include "unity.h"
#include "app.h"
#include "app_fakes.h"
#include <string.h>
void setUp(void) { app_fakes_reset(); }

void tearDown(void)
{
}

static void expect_log(const char* text)
{
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(app_log, text), text);
}

static void test_app_initializes_and_reports_verified_checks(void)
{
    TEST_ASSERT_TRUE(app_init());
    TEST_ASSERT_EQUAL_UINT16(90U, app_angle);
    TEST_ASSERT_EQUAL_UINT8(25U, app_percent);
    expect_log("STARTUP SELF-TEST");
    expect_log("id=0x5640");
    expect_log("id=0xEF4017 check=write_read");
    expect_log("Bring-up  | status=OK");
}

static void test_app_rejects_failed_initialization(void)
{
    const enum app_failure failures[] = {
        FAIL_FLASH_INIT, FAIL_CAMERA_INIT, FAIL_SERVO_INIT,
        FAIL_PHOTO_INIT, FAIL_BACKLIGHT_INIT, FAIL_BRIGHTNESS, FAIL_BACKLIGHT_START,
        FAIL_ANGLE, FAIL_SERVO_START
    };
    for (unsigned i = 0; i < sizeof(failures) / sizeof(failures[0]); i++)
    {
        app_fakes_reset();
        app_failure = failures[i];
        TEST_ASSERT_FALSE(app_init());
    }
}

static void test_app_reports_device_errors_without_stopping_other_checks(void)
{
    const enum app_failure failures[] = {
        FAIL_FLASH_ID_READ, FAIL_FLASH_ID_VALUE, FAIL_ERASE,
        FAIL_PROGRAM, FAIL_READ, FAIL_COMPARE, FAIL_CAMERA_READ, FAIL_CAMERA_ID, FAIL_UART_START
    };
    for (unsigned i = 0; i < sizeof(failures) / sizeof(failures[0]); i++)
    {
        app_fakes_reset();
        app_failure = failures[i];
        TEST_ASSERT_TRUE(app_init());
        expect_log("Bring-up  | status=ERROR");
    }
}

static void test_app_interrupt_events_echo_and_periodic_bringup(void)
{
    TEST_ASSERT_TRUE(app_init());
    app_log_clear();
    app_process(0U);
    app_button_edge(false, true, 1U);
    app_button_edge(true, true, 1U);
    app_process(10U);
    TEST_ASSERT_EQUAL_STRING("", app_log);
    app_process(31U);
    expect_log("name=trigger event=pressed");
    expect_log("name=mode event=pressed");
    app_log_clear();
    app_process(32U);
    TEST_ASSERT_EQUAL_STRING("", app_log);
    strcpy(app_uart_line, "hello");
    app_process(33U);
    expect_log("[UART2 RX] hello");
    TEST_ASSERT_EQUAL_STRING("STM32 Received: hello\r\n", app_uart_output);
    for (unsigned n = 1U; n <= 3U; n++)
    {
        app_uart_write_calls = 0;
        app_uart_fail_at = n;
        strcpy(app_uart_line, "fail");
        app_log_clear();
        app_process(33U + n);
        expect_log("[UART2 TX] status=ERROR");
    }
    app_uart_fail_at = 0;
    app_log_clear();
    app_process(1999U);
    TEST_ASSERT_EQUAL_STRING("", app_log);
    TEST_ASSERT_EQUAL_UINT(0U, app_adc_reads);
    app_process(2000U);
    expect_log("SYSTEM STATUS");
    expect_log("Photo ADC | status=OK");
    TEST_ASSERT_EQUAL_UINT16(45U, app_angle);
    TEST_ASSERT_EQUAL_UINT8(75U, app_percent);
    TEST_ASSERT_EQUAL_UINT(1U, app_adc_reads);
    app_photo_ok = false;
    app_failure = FAIL_CAMERA_READ;
    app_log_clear();
    app_process(4000U);
    expect_log("Photo ADC | status=ERROR");
    expect_log("Camera    | status=ERROR");
    TEST_ASSERT_EQUAL_UINT16(135U, app_angle);
    TEST_ASSERT_EQUAL_UINT8(25U, app_percent);
    app_failure = FAIL_FLASH_ID_READ;
    app_log_clear();
    app_process(6000U);
    expect_log("Flash     | status=ERROR");
    app_failure = FAIL_CAMERA_ID;
    app_log_clear();
    app_process(8000U);
    expect_log("Camera    | status=ERROR");
    app_failure = FAIL_FLASH_ID_VALUE;
    app_log_clear();
    app_process(10000U);
    expect_log("Flash     | status=ERROR");
    app_failure = FAIL_BRIGHTNESS;
    app_log_clear();
    app_process(12000U);
    expect_log("Backlight | status=ERROR");
    app_failure = FAIL_ANGLE;
    app_log_clear();
    app_process(14000U);
    expect_log("Servo     | status=ERROR");
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_app_initializes_and_reports_verified_checks);
    RUN_TEST(test_app_rejects_failed_initialization);
    RUN_TEST(test_app_reports_device_errors_without_stopping_other_checks);
    RUN_TEST(test_app_interrupt_events_echo_and_periodic_bringup);
    return UNITY_END();
}
