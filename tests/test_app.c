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
    expect_log("id=0xEF4017 check=chip_id");
    expect_log("USART2    | status=OK");
    TEST_ASSERT_EQUAL_UINT(0U, app_flash_mutations);
    TEST_ASSERT_EQUAL_UINT(1U, app_storage_init_calls);
    expect_log("littlefs=OK");
    expect_log("result=OK");
    TEST_ASSERT_EQUAL_STRING("verifeye:/$ ", app_uart_output);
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
        FAIL_FLASH_ID_READ, FAIL_FLASH_ID_VALUE,
        FAIL_CAMERA_READ, FAIL_CAMERA_ID, FAIL_UART_START
    };
    for (unsigned i = 0; i < sizeof(failures) / sizeof(failures[0]); i++)
    {
        app_fakes_reset();
        app_failure = failures[i];
        TEST_ASSERT_EQUAL(app_failure != FAIL_UART_START, app_init());
        expect_log("Bring-up  | status=ERROR");
    }
}

static void test_app_interrupt_events_and_periodic_bringup(void)
{
    TEST_ASSERT_TRUE(app_init());
    app_uart_output[0] = '\0';
    app_uart_write_calls = 0U;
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
    TEST_ASSERT_EQUAL_STRING("verifeye:/$ ", app_uart_output);
    TEST_ASSERT_EQUAL_UINT(1U, app_uart_write_calls);
    for (unsigned n = 1U; n <= 2U; n++)
    {
        app_uart_write_calls = 0;
        app_uart_fail_at = n;
        strcpy(app_uart_line, "echo fail");
        app_log_clear();
        app_process(33U + n);
        expect_log("[USART2 TX] status=ERROR");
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

static void test_app_keeps_uart_alive_on_mount_failure_and_reports_degraded(void)
{
    app_storage_result = STORAGE_CORRUPT;
    TEST_ASSERT_TRUE(app_init());
    expect_log("littlefs=UNFORMATTED_OR_CORRUPT");
    expect_log("result=DEGRADED");
    expect_log("Bring-up  | status=ERROR");
    TEST_ASSERT_EQUAL_UINT(0U, app_flash_mutations);
    app_process(16000U);
    TEST_ASSERT_EQUAL_UINT16(90U, app_angle);
    app_fakes_reset();
    app_failure = FAIL_FLASH_ID_VALUE;
    TEST_ASSERT_TRUE(app_init());
    TEST_ASSERT_EQUAL_UINT(0U, app_storage_init_calls);
    expect_log("littlefs=IO_ERROR");
}

static void test_app_rejects_failed_uart_startup_report(void)
{
    app_log_write_ok = false;
    TEST_ASSERT_FALSE(app_init());
    expect_log("check=startup_report");
}

static void submit_uart_command(const char *command)
{
    app_uart_output[0] = '\0';
    strcpy(app_uart_line, command);
    app_process(16001U);
}

static void test_app_formats_only_after_exact_confirmation(void)
{
    app_storage_result = STORAGE_CORRUPT;
    TEST_ASSERT_TRUE(app_init());
    TEST_ASSERT_EQUAL_UINT(0U, app_storage_provision_calls);
    submit_uart_command("format");
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "Send: format confirm"));
    submit_uart_command("format confirm extra");
    TEST_ASSERT_EQUAL_UINT(0U, app_storage_provision_calls);
    submit_uart_command("format confirm");
    TEST_ASSERT_EQUAL_UINT(0U, app_storage_provision_calls);
    submit_uart_command("format");
    submit_uart_command("format confirm");
    TEST_ASSERT_EQUAL_UINT(1U, app_storage_provision_calls);
    TEST_ASSERT_EQUAL_STRING("verifeye:/$ ", app_uart_output);
    submit_uart_command("format confirm");
    TEST_ASSERT_EQUAL_UINT(1U, app_storage_provision_calls);
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "ERR format"));
}

static void test_app_checks_flash_before_formatting_and_reports_failure(void)
{
    app_storage_result = STORAGE_CORRUPT;
    TEST_ASSERT_TRUE(app_init());
    app_failure = FAIL_FLASH_ID_READ;
    submit_uart_command("format");
    submit_uart_command("format confirm");
    TEST_ASSERT_EQUAL_UINT(0U, app_storage_provision_calls);
    TEST_ASSERT_EQUAL_STRING("LittleFS format: IO_ERROR\r\nverifeye:/$ ", app_uart_output);

    app_failure = FAIL_NONE;
    TEST_ASSERT_TRUE(app_init());
    app_provision_result = STORAGE_NO_SPACE;
    submit_uart_command("format");
    submit_uart_command("format confirm");
    TEST_ASSERT_EQUAL_UINT(1U, app_storage_provision_calls);
    TEST_ASSERT_EQUAL_STRING("LittleFS format: NO_SPACE\r\nverifeye:/$ ", app_uart_output);
}

static void test_app_storage_check_and_cat(void)
{
    TEST_ASSERT_TRUE(app_init());
    submit_uart_command("storage test");
    TEST_ASSERT_EQUAL_UINT(1U, app_check_calls);
    TEST_ASSERT_EQUAL_STRING("verifeye:/$ ", app_uart_output);
    submit_uart_command("cat");
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "Usage: cat"));
    submit_uart_command("cat /missing");
    TEST_ASSERT_EQUAL_STRING("cat: NOT_FOUND\r\nverifeye:/$ ", app_uart_output);

    submit_uart_command("cat \t/logs/check.txt  ");
    TEST_ASSERT_EQUAL_UINT(0U, app_cat_close_calls);
    app_process(16002U);
    TEST_ASSERT_EQUAL_STRING("VerifEye LittleFS persistence check\r\n", app_uart_output);
    app_process(16003U);
    TEST_ASSERT_EQUAL_UINT(1U, app_cat_close_calls);

    submit_uart_command("cat /logs/check.txt");
    app_cat_read_result = STORAGE_IO;
    app_process(16002U);
    TEST_ASSERT_EQUAL_STRING("cat: IO_ERROR\r\nverifeye:/$ ", app_uart_output);
    TEST_ASSERT_EQUAL_UINT(2U, app_cat_close_calls);

    app_cat_read_result = STORAGE_OK;
    submit_uart_command("cat /logs/check.txt");
    app_uart_fail_at = app_uart_write_calls + 1U;
    app_process(16002U);
    TEST_ASSERT_EQUAL_STRING("cat: IO_ERROR\r\nverifeye:/$ ", app_uart_output);
    TEST_ASSERT_EQUAL_UINT(3U, app_cat_close_calls);
}

static void test_app_writes_text_to_new_file(void)
{
    TEST_ASSERT_TRUE(app_init());
    submit_uart_command("write /logs/console.txt");
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "Usage: write"));
    TEST_ASSERT_EQUAL_STRING("", app_written_path);

    submit_uart_command("write /logs/console.txt VerifEye USART3 OK");
    TEST_ASSERT_EQUAL_STRING("verifeye:/$ ", app_uart_output);
    TEST_ASSERT_EQUAL_STRING("/logs/console.txt", app_written_path);
    TEST_ASSERT_EQUAL_STRING("VerifEye USART3 OK", app_written_text);

    app_check_result = STORAGE_EXISTS;
    submit_uart_command("write /logs/console.txt second attempt");
    TEST_ASSERT_EQUAL_STRING("write: EXISTS\r\nverifeye:/$ ", app_uart_output);
}

static void test_app_routes_diagnostics_separately_during_cat(void)
{
    TEST_ASSERT_TRUE(app_init());
    submit_uart_command("cat /logs/check.txt");
    app_log_clear();
    app_process(18000U);
    TEST_ASSERT_EQUAL_STRING("VerifEye LittleFS persistence check\r\n", app_uart_output);
    expect_log("SYSTEM STATUS");
    app_process(18001U);
    TEST_ASSERT_EQUAL_UINT(1U, app_cat_close_calls);
}

static void test_app_lists_directories_over_cli(void)
{
    TEST_ASSERT_TRUE(app_init());
    submit_uart_command("ls");
    for (uint32_t at = 18002U; at <= 18005U; ++at) { app_process(at); }
    TEST_ASSERT_EQUAL_STRING("logs/\r\nverifeye:/$ ", app_uart_output);

    strcpy(app_uart_line, "ls /logs");
    app_uart_output[0] = '\0';
    app_process(18006U);
    for (uint32_t at = 18007U; at <= 18010U; ++at) { app_process(at); }
    TEST_ASSERT_EQUAL_STRING("mydata.txt (20 bytes)\r\nverifeye:/$ ", app_uart_output);

    strcpy(app_uart_line, "ls /defects");
    app_uart_output[0] = '\0';
    app_process(18011U);
    for (uint32_t at = 18012U; at <= 18014U; ++at) { app_process(at); }
    TEST_ASSERT_EQUAL_STRING("(empty)\r\nverifeye:/$ ", app_uart_output);

    strcpy(app_uart_line, "ls /missing");
    app_uart_output[0] = '\0';
    app_process(18015U);
    TEST_ASSERT_EQUAL_STRING("ls: NOT_FOUND\r\nverifeye:/$ ", app_uart_output);

    strcpy(app_uart_line, " \tls\t /logs/ \t");
    app_uart_output[0] = '\0';
    app_process(18016U);
    for (uint32_t at = 18017U; at <= 18020U; ++at) { app_process(at); }
    TEST_ASSERT_EQUAL_STRING("mydata.txt (20 bytes)\r\nverifeye:/$ ", app_uart_output);
}

static void test_app_console_navigation_and_mutations(void)
{
    TEST_ASSERT_TRUE(app_init());
    submit_uart_command("help");
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "append"));
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "echo [text]"));
    submit_uart_command("echo kdk");
    TEST_ASSERT_EQUAL_STRING("kdk\r\nverifeye:/$ ", app_uart_output);
    submit_uart_command("echo first  second");
    TEST_ASSERT_EQUAL_STRING("first  second\r\nverifeye:/$ ", app_uart_output);
    submit_uart_command("echo");
    TEST_ASSERT_EQUAL_STRING("\r\nverifeye:/$ ", app_uart_output);
    submit_uart_command("status");
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "littlefs=OK mounted=1"));
    submit_uart_command("cd /logs/");
    TEST_ASSERT_EQUAL_STRING("verifeye:/logs$ ", app_uart_output);
    submit_uart_command("pwd");
    TEST_ASSERT_EQUAL_STRING("/logs\r\nverifeye:/logs$ ", app_uart_output);

    submit_uart_command("mkdir today");
    TEST_ASSERT_EQUAL_STRING("verifeye:/logs$ ", app_uart_output);
    TEST_ASSERT_EQUAL_STRING("/logs/today", app_written_path);
    submit_uart_command("append ./today/../notes.txt second line");
    TEST_ASSERT_EQUAL_STRING("verifeye:/logs$ ", app_uart_output);
    TEST_ASSERT_EQUAL_STRING("/logs/notes.txt", app_written_path);
    TEST_ASSERT_EQUAL_STRING("second line", app_written_text);
    submit_uart_command("mv notes.txt /defects/notes.txt");
    TEST_ASSERT_EQUAL_STRING("verifeye:/logs$ ", app_uart_output);
    TEST_ASSERT_EQUAL_STRING("/defects/notes.txt", app_written_text);
    submit_uart_command("rm notes.txt");
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "Usage: rm confirm"));
    submit_uart_command("rm confirm /defects/notes.txt");
    TEST_ASSERT_EQUAL_STRING("verifeye:/logs$ ", app_uart_output);
    submit_uart_command("rmdir confirm /logs");
    TEST_ASSERT_EQUAL_STRING("rmdir: INVALID\r\nverifeye:/logs$ ", app_uart_output);
    submit_uart_command("rmdir confirm today");
    TEST_ASSERT_EQUAL_STRING("verifeye:/logs$ ", app_uart_output);
    submit_uart_command("write /defects/.pending private");
    TEST_ASSERT_EQUAL_STRING("write: INVALID\r\nverifeye:/logs$ ", app_uart_output);

    submit_uart_command("cd /missing");
    TEST_ASSERT_EQUAL_STRING("cd: NOT_FOUND\r\nverifeye:/logs$ ", app_uart_output);
    submit_uart_command("pwd");
    TEST_ASSERT_EQUAL_STRING("/logs\r\nverifeye:/logs$ ", app_uart_output);
    submit_uart_command("cd ../../..");
    TEST_ASSERT_EQUAL_STRING("verifeye:/$ ", app_uart_output);
    submit_uart_command("pwd");
    TEST_ASSERT_EQUAL_STRING("/\r\nverifeye:/$ ", app_uart_output);
}

static void test_app_console_controller_commands(void)
{
    TEST_ASSERT_TRUE(app_init());
    submit_uart_command("snap");
    TEST_ASSERT_EQUAL_STRING("snap: UNAVAILABLE\r\nverifeye:/$ ", app_uart_output);
    submit_uart_command("stats");
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "rx_overflow=0"));
    submit_uart_command("stats reset");
    TEST_ASSERT_EQUAL_STRING("verifeye:/$ ", app_uart_output);
    submit_uart_command("stats wrong");
    TEST_ASSERT_EQUAL_STRING("stats: INVALID\r\nverifeye:/$ ", app_uart_output);
    submit_uart_command("gate 9999");
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "Usage: gate"));
    submit_uart_command("gate 91");
    TEST_ASSERT_EQUAL_STRING("verifeye:/$ ", app_uart_output);
    app_process(22000U);
    TEST_ASSERT_EQUAL_UINT16(91U, app_angle);

    app_failure = FAIL_ANGLE;
    submit_uart_command("gate 90");
    TEST_ASSERT_EQUAL_STRING("gate: IO_ERROR\r\nverifeye:/$ ", app_uart_output);
    app_failure = FAIL_NONE;
    app_storage_result = STORAGE_CORRUPT;
    TEST_ASSERT_TRUE(app_init());
    submit_uart_command("gate 90");
    TEST_ASSERT_EQUAL_STRING("gate: FAULT\r\nverifeye:/$ ", app_uart_output);
}

static void test_app_console_prompt_after_enter_and_file_end(void)
{
    TEST_ASSERT_TRUE(app_init());
    submit_uart_command("cd /logs");
    TEST_ASSERT_EQUAL_STRING("verifeye:/logs$ ", app_uart_output);
    app_uart_blank_line = true;
    app_uart_output[0] = '\0';
    app_process(16002U);
    TEST_ASSERT_EQUAL_STRING("verifeye:/logs$ ", app_uart_output);

    app_cat_no_newline = true;
    submit_uart_command("cat check.txt");
    TEST_ASSERT_EQUAL_STRING("", app_uart_output);
    app_process(16003U);
    TEST_ASSERT_EQUAL_STRING("VerifEye LittleFS persistence check", app_uart_output);
    app_process(16004U);
    TEST_ASSERT_EQUAL_STRING("VerifEye LittleFS persistence check\r\nverifeye:/logs$ ", app_uart_output);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_app_initializes_and_reports_verified_checks);
    RUN_TEST(test_app_rejects_failed_initialization);
    RUN_TEST(test_app_reports_device_errors_without_stopping_other_checks);
    RUN_TEST(test_app_interrupt_events_and_periodic_bringup);
    RUN_TEST(test_app_keeps_uart_alive_on_mount_failure_and_reports_degraded);
    RUN_TEST(test_app_rejects_failed_uart_startup_report);
    RUN_TEST(test_app_formats_only_after_exact_confirmation);
    RUN_TEST(test_app_checks_flash_before_formatting_and_reports_failure);
    RUN_TEST(test_app_storage_check_and_cat);
    RUN_TEST(test_app_writes_text_to_new_file);
    RUN_TEST(test_app_routes_diagnostics_separately_during_cat);
    RUN_TEST(test_app_lists_directories_over_cli);
    RUN_TEST(test_app_console_navigation_and_mutations);
    RUN_TEST(test_app_console_controller_commands);
    RUN_TEST(test_app_console_prompt_after_enter_and_file_end);
    return UNITY_END();
}
