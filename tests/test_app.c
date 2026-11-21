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
    TEST_ASSERT_EQUAL_UINT8(70U, app_percent);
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
    expect_log("CAMERA CMD=1 result=0 state=2");
    app_log_clear();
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
    TEST_ASSERT_EQUAL_UINT8(70U, app_percent);
    TEST_ASSERT_EQUAL_UINT(1U, app_adc_reads);
    app_photo_ok = false;
    app_failure = FAIL_CAMERA_READ;
    app_log_clear();
    app_process(4000U);
    expect_log("Photo ADC | status=ERROR");
    expect_log("Camera    | status=ERROR");
    TEST_ASSERT_EQUAL_UINT16(135U, app_angle);
    TEST_ASSERT_EQUAL_UINT8(70U, app_percent);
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

static void test_camera_boot_request_and_processing_order(void)
{
    TEST_ASSERT_TRUE(app_init());
    TEST_ASSERT_TRUE(app_capture_prerequisites);
    TEST_ASSERT_EQUAL_UINT(1, app_capture_inits);
    TEST_ASSERT_EQUAL_UINT(CAMERA_DIAGNOSTIC_COLOR_BARS, app_bars_calls);
    TEST_ASSERT_EQUAL_UINT(CAMERA_DIAGNOSTIC_COLOR_BARS, g_camera_debug.color_bars);
    TEST_ASSERT_EQUAL_UINT(CAMERA_DEBUG_CAPTURE, g_camera_debug.command);
    expect_log("CAMERA INIT result=0");
    app_process(0);
    app_process(1);
    TEST_ASSERT_EQUAL_UINT(1, app_capture_requests);
    TEST_ASSERT_EQUAL_UINT(2, app_capture_polls);
    TEST_ASSERT_EQUAL_UINT(2, app_diagnostic_polls);
    TEST_ASSERT_TRUE(app_capture_order < app_diagnostic_order);
    TEST_ASSERT_TRUE(app_diagnostic_order < app_buttons_order);
    g_camera_debug.command = CAMERA_DEBUG_RELEASE;
    g_camera_debug.command_result = VE_NOT_READY;
    app_process(2);
    expect_log("CAMERA CMD=2 result=2 state=2");
    TEST_ASSERT_EQUAL_UINT(0, g_camera_debug.command);
}

static void test_camera_init_failure_is_nonfatal_and_diagnosed(void)
{
    app_capture_init_result = VE_IO_ERROR;
    g_camera_debug.sensor_error = 3;
    g_camera_debug.failed_register = 0x3008;
    g_camera_debug.expected_register_value = 0x82;
    g_camera_debug.observed_register_value = 0x42;
    TEST_ASSERT_TRUE(app_init());
    expect_log("CAMERA INIT result=4 sensor_error=3 reg=0x3008 expected=0x82 observed=0x42");
    TEST_ASSERT_EQUAL_UINT(0, app_bars_calls);
    TEST_ASSERT_EQUAL_UINT(0, g_camera_debug.command);
    app_process(0);
    TEST_ASSERT_EQUAL_UINT(0, app_capture_requests);
    TEST_ASSERT_EQUAL_UINT16(90, app_angle);
}

static void test_camera_mode_failure_prevents_capture(void)
{
    app_bars_result = VE_IO_ERROR;
    TEST_ASSERT_TRUE(app_init());
#if CAMERA_DIAGNOSTIC_COLOR_BARS
    expect_log("CAMERA INIT result=4");
    TEST_ASSERT_EQUAL_UINT(0, g_camera_debug.command);
    app_process(0);
    TEST_ASSERT_EQUAL_UINT(0, app_capture_requests);
#else
    expect_log("CAMERA INIT result=0");
    TEST_ASSERT_EQUAL_UINT(0, app_bars_calls);
    TEST_ASSERT_EQUAL_UINT(CAMERA_DEBUG_CAPTURE, g_camera_debug.command);
#endif
}

static void test_camera_terminal_reports_once_per_sequence(void)
{
    TEST_ASSERT_TRUE(app_init());
    app_process(0);
    app_log_clear();
    app_process(1);
    TEST_ASSERT_EQUAL_STRING("", app_log);
    g_camera_debug.state = CAMERA_FRAME_READY;
    g_camera_debug.result = VE_OK;
    g_camera_debug.payload_bytes = CAMERA_FRAME_BYTES;
    g_camera_debug.guard_before_ok = g_camera_debug.guard_after_ok = 1;
    g_camera_debug.events = 3;
    app_process(2);
    expect_log("CAMERA DONE state=3 result=0 seq=1");
    expect_log("bytes=153600");
    expect_log("guards=1/1 events=3 remaining=0 dcmi=0 dma=0");
    app_log_clear();
    app_process(3);
    TEST_ASSERT_EQUAL_STRING("", app_log);
    g_camera_debug.sequence = 2;
    g_camera_debug.state = CAMERA_FAILED;
    g_camera_debug.result = VE_TIMEOUT;
    app_process(4);
    expect_log("CAMERA DONE state=4 result=5 seq=2");
    app_log_clear();
    app_process(5);
    TEST_ASSERT_EQUAL_STRING("", app_log);
    g_camera_debug.sequence = 3;
    g_camera_debug.state = CAMERA_FRAME_READY;
    g_camera_debug.result = VE_OK;
    app_process(6);
    expect_log("CAMERA DONE state=3 result=0 seq=3");
    TEST_ASSERT_EQUAL_UINT(1, app_capture_requests);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_app_initializes_and_reports_verified_checks);
    RUN_TEST(test_app_rejects_failed_initialization);
    RUN_TEST(test_app_reports_device_errors_without_stopping_other_checks);
    RUN_TEST(test_camera_boot_request_and_processing_order);
    RUN_TEST(test_camera_init_failure_is_nonfatal_and_diagnosed);
    RUN_TEST(test_camera_mode_failure_prevents_capture);
    RUN_TEST(test_camera_terminal_reports_once_per_sequence);
    RUN_TEST(test_app_interrupt_events_echo_and_periodic_bringup);
    return UNITY_END();
}
