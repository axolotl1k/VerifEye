#include "unity.h"
#include "app.h"
#include "console.h"
#include "measurements.h"
#include "app_fakes.h"
#include "storage_work.h"
#include <string.h>
void setUp(void) { app_fakes_reset(); }

void tearDown(void)
{
    console_attach_task(NULL, NULL);
    storage_work_init(NULL, NULL);
}

static void expect_log(const char* text)
{
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(app_log, text), text);
}

static unsigned app_calls;
static void wait_for_app(void) { console_process_app(); }
static void app_replied(void) { ++app_calls; }
static void defer_storage(void) {}

static void test_console_routes_control_to_the_app_and_handles_echo_locally(void)
{
    TEST_ASSERT_TRUE(app_init());
    console_attach_task(wait_for_app, app_replied);
    storage_work_init(defer_storage, NULL);
    TEST_ASSERT_TRUE(storage_work_submit_remount());
    app_calls = 0U;
    app_uart_output[0] = '\0';
    strcpy(app_uart_line, "echo queued");
    TEST_ASSERT_TRUE(console_process());
    TEST_ASSERT_EQUAL_UINT(0U, app_calls);
    TEST_ASSERT_EQUAL_STRING("queued\r\nverifeye:/$ ", app_uart_output);

    app_uart_output[0] = '\0';
    strcpy(app_uart_line, "gate 45");
    TEST_ASSERT_TRUE(console_process());
    TEST_ASSERT_EQUAL_UINT(1U, app_calls);
    TEST_ASSERT_EQUAL_UINT16(45U, app_angle);

    strcpy(app_uart_line, "status");
    TEST_ASSERT_TRUE(console_process());
    TEST_ASSERT_EQUAL_UINT(2U, app_calls);
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "inspection=IDLE mode=MANUAL"));
    TEST_ASSERT_TRUE(storage_work_busy());
    TEST_ASSERT_EQUAL_UINT(0U, app_storage_remount_calls);
}

static void test_measurement_window_reports_wraparound_and_reaction(void)
{
    TEST_ASSERT_TRUE(app_init());
    strcpy(app_uart_line, "measure start S3");
    console_process();
    expect_log("MEASURE BEGIN scenario=S3 clock_hz=1000000");
    TEST_ASSERT_TRUE(measurements_active());

    app_perf_cycles = UINT32_MAX - 999U;
    app_perf_ms = 100U;
    (void)measurements_loop_start(app_perf_ms);
    (void)measurements_adc_start(app_perf_ms);
    app_perf_cycles = 3000U;
    app_perf_ms = 104U;
    (void)measurements_loop_start(app_perf_ms);
    (void)measurements_adc_start(app_perf_ms);
    measurements_reaction(MEASURE_STOP, 100U, UINT32_MAX - 999U);

    strcpy(app_uart_line, "measure stop");
    console_process();
    TEST_ASSERT_FALSE(measurements_active());
    expect_log("adc_missed_slots=1");
    expect_log("name=loop_period n=1 min_us=4000 avg_us=4000 max_us=4000");
    expect_log("name=adc_abs_jitter n=1 min_us=2000 avg_us=2000 max_us=2000");
    expect_log("name=stop_response n=1 min_us=4000 avg_us=4000 max_us=4000");
    expect_log("name=stop_systick n=1 min_us=4000 avg_us=4000 max_us=4000");
    expect_log("MEASURE END scenario=S3");
}

static void test_measurement_window_ignores_operations_started_before_it(void)
{
    TEST_ASSERT_TRUE(app_init());
    TEST_ASSERT_TRUE(measurements_start('2'));
    app_perf_cycles = 1000U;
    app_perf_ms = 10U;
    const uint32_t unstamped_adc = measurements_adc_start(app_perf_ms);
    TEST_ASSERT_EQUAL_UINT32(0U, unstamped_adc);
    TEST_ASSERT_EQUAL_UINT32(1000U, measurements_loop_start(app_perf_ms));

    app_perf_cycles = 1250U;
    app_perf_ms = 11U;
    (void)measurements_adc_end(unstamped_adc);
    measurements_flash_write(9U, 800U, 450U);
    measurements_flash_write(10U, 999U, 251U);
    measurements_flash_write(10U, 1050U, 200U);

    TEST_ASSERT_TRUE(measurements_stop());
    expect_log("name=adc_task n=0");
    expect_log("name=flash_write n=1 min_us=200 avg_us=200 max_us=200");
    TEST_ASSERT_EQUAL_UINT32(0U, measurements_task_end(MEASURE_FSM, 1200U));
    TEST_ASSERT_FALSE(measurements_stop());
}

static void test_measurement_reports_rtos_task_deltas_and_memory(void)
{
    TEST_ASSERT_TRUE(app_init());
    app_rtos_stats = (platform_rtos_stats_t){
        .count = 2U, .clock_hz = 1000000U, .tick_hz = 1000U, .heap_reserved = 28672U,
        .heap_free = 3600U, .heap_min_free = 3500U,
        .tasks = {
            {.name = "ADC", .id = 2U, .priority = 3U, .cycles = UINT64_C(9000000000),
             .stack_usable_bytes = 1020U, .stack_min_free_bytes = 800U},
            {.name = "IDLE", .id = 7U, .cycles = UINT64_C(8000000000)},
        },
    };
    strcpy(app_uart_line, "measure start S3");
    TEST_ASSERT_TRUE(console_process());
    TEST_ASSERT_TRUE(app_rtos_trace_enabled);
    (void)measurements_loop_start(0U);

    const platform_rtos_task_t adc = app_rtos_stats.tasks[0];
    app_rtos_stats.tasks[0] = app_rtos_stats.tasks[1];
    app_rtos_stats.tasks[0].cycles += 750000U;
    app_rtos_stats.tasks[1] = adc;
    app_rtos_stats.tasks[1].cycles += 250000U;
    app_perf_cycles = 1000000U;
    app_perf_ms = 1000U;
    app_rtos_overhead = (platform_rtos_overhead_t){
        .timings = {
            [RTOS_TICK_HANDLER] = {.count = 2U, .min_cycles = 180U, .max_cycles = 220U, .sum_cycles = 400U},
            [RTOS_NOTIFY_SWITCH] = {.count = 1U, .min_cycles = 250U, .max_cycles = 250U, .sum_cycles = 250U},
            [RTOS_MODE_ISR_TO_TASK] = {.count = 3U, .min_cycles = 290U, .max_cycles = 410U, .sum_cycles = 1050U},
        },
        .trace_count = 2U, .trace_has_stop = true, .stop_offset_cycles = 38U,
    };
    strcpy(app_uart_line, "measure stop");
    TEST_ASSERT_TRUE(console_process());
    expect_log("MEASURE RTOS CONFIG tick_hz=1000 clock_hz=1000000");
    expect_log("MEASURE RTOS HEAP reserved_bytes=28672 free_bytes=3600 min_free_bytes=3500 peak_used_bytes=25172");
    expect_log("name=\"IDLE\" priority=0 run_s=0.750000 load_permille=750");
    expect_log("name=\"ADC\" priority=3 run_s=0.250000 load_permille=250 stack_usable_bytes=1020 stack_min_free_bytes=800");
    expect_log("name=tick_handler n=2 min_cycles=180 avg_cycles=200 max_cycles=220");
    expect_log("name=notify_to_task n=1 min_cycles=250 avg_cycles=250 max_cycles=250");
    expect_log("name=mode_isr_to_task n=3 min_cycles=290 avg_cycles=350 max_cycles=410");
    expect_log("MEASURE RTOS TRACE n=2 stop=1 stop_offset_cycles=38");
    expect_log("MEASURE RTOS SWITCH offset_cycles=42 task_id=3\r\nMEASURE END scenario=S3");
}

static void test_app_initializes_and_reports_verified_checks(void)
{
    TEST_ASSERT_TRUE(app_init());
    TEST_ASSERT_EQUAL_UINT16(80U, app_angle);
    TEST_ASSERT_EQUAL_UINT8(0U, app_percent);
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

static void test_app_reports_failed_adc_read_at_startup(void)
{
    app_photo_ok = false;
    TEST_ASSERT_TRUE(app_init());
    expect_log("Photo ADC | status=ERROR");
    expect_log("Bring-up  | status=ERROR");
    expect_log("result=DEGRADED");
    TEST_ASSERT_EQUAL_STRING("verifeye:/$ ", app_uart_output);
}

static void test_app_schedules_adc_and_uses_buttons_for_inspection(void)
{
    TEST_ASSERT_TRUE(app_init());
    app_uart_output[0] = '\0';
    app_uart_write_calls = 0U;
    app_process(0U);
    app_log_clear();

    TEST_ASSERT_EQUAL_UINT(2U, app_adc_reads);
    app_process(1U);
    TEST_ASSERT_EQUAL_UINT(2U, app_adc_reads);
    app_process(2U);
    TEST_ASSERT_EQUAL_UINT(3U, app_adc_reads);
    app_process(2000U);
    TEST_ASSERT_EQUAL_UINT16(80U, app_angle);
    TEST_ASSERT_EQUAL_UINT8(0U, app_percent);
    TEST_ASSERT_EQUAL_STRING("", app_log);

    app_button_edge(false, true, 2001U);
    app_process(2030U);
    TEST_ASSERT_EQUAL_UINT(0U, app_sort_writes);
    app_process(2031U);
    expect_log("error=ERR_CAMERA_UNAVAILABLE");
    app_process(2032U);
    TEST_ASSERT_EQUAL_UINT(1U, app_sort_writes);
    TEST_ASSERT_EQUAL_STRING("ERR_CAMERA_UNAVAILABLE", app_sort_error);
    app_process(2040U);
    TEST_ASSERT_EQUAL_UINT(1U, app_sort_writes);

    app_button_edge(false, false, 2041U);
    app_process(2071U);
    app_button_edge(false, true, 2072U);
    app_process(2102U);
    expect_log("state=IDLE mode=MANUAL error=NONE");

    app_button_edge(true, true, 2103U);
    app_process(2133U);
    app_button_edge(true, false, 2134U);
    app_process(2164U);
    expect_log("state=IDLE mode=AUTO error=NONE");

    app_button_edge(true, true, 2165U);
    app_process(2195U);
    app_process(2995U);
    expect_log("error=ERR_STOP");

    app_uart_output[0] = '\0';
    strcpy(app_uart_line, "hello");
    app_process(2996U);
    TEST_ASSERT_EQUAL_STRING("verifeye:/$ ", app_uart_output);
    for (unsigned n = 1U; n <= 2U; n++)
    {
        app_uart_write_calls = 0U;
        app_uart_fail_at = n;
        strcpy(app_uart_line, "echo fail");
        app_log_clear();
        app_process(2996U + n);
        expect_log("[USART2 TX] status=ERROR");
    }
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
    TEST_ASSERT_EQUAL_UINT16(80U, app_angle);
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
    app_photo_ok = false;
    app_process(18000U);
    TEST_ASSERT_EQUAL_STRING("VerifEye LittleFS persistence check\r\n", app_uart_output);
    expect_log("state=FAULT mode=MANUAL error=ERR_SENSOR");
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
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "camera=UNAVAILABLE inference=UNAVAILABLE"));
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
    submit_uart_command("gate 81");
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "Usage: gate <20..80>"));
    submit_uart_command("gate 45");
    TEST_ASSERT_EQUAL_STRING("verifeye:/$ ", app_uart_output);
    app_process(22000U);
    TEST_ASSERT_EQUAL_UINT16(45U, app_angle);

    app_failure = FAIL_ANGLE;
    submit_uart_command("gate 80");
    TEST_ASSERT_EQUAL_STRING("gate: IO_ERROR\r\nverifeye:/$ ", app_uart_output);
    app_failure = FAIL_NONE;
    app_storage_result = STORAGE_CORRUPT;
    TEST_ASSERT_TRUE(app_init());
    submit_uart_command("gate 80");
    TEST_ASSERT_EQUAL_STRING("gate: FAULT\r\nverifeye:/$ ", app_uart_output);
}

static inspection_result_t snap_request_result, snap_frame_result;
static unsigned snap_requests, snap_releases;
static uint16_t snap_stride;

static inspection_result_t fake_snap_request(void)
{
    ++snap_requests;
    return snap_request_result;
}

static inspection_result_t fake_snap_get(inspection_frame_t *frame)
{
    static const uint8_t pixels[] = {0, 0, 255, 255, 0, 0, 255, 255};
    if (snap_frame_result != INS_OK) { return snap_frame_result; }
    *frame = (inspection_frame_t){
        .pixels = pixels, .bytes = sizeof(pixels), .sequence = 12U,
        .width = 2U, .height = 2U, .stride = snap_stride, .format = INS_RGB565_LE,
    };
    return INS_OK;
}

static inspection_result_t fake_snap_release(uint32_t sequence)
{
    TEST_ASSERT_EQUAL_UINT32(12U, sequence);
    ++snap_releases;
    return INS_OK;
}

static void init_snap_console(inspection_t *machine)
{
    static storage_result_t storage = STORAGE_OK;
    static const inspection_services_t services = {
        .camera_available = true, .capture_request = fake_snap_request,
        .frame_get = fake_snap_get, .frame_release = fake_snap_release,
    };
    *machine = (inspection_t){.services = &services};
    snap_request_result = INS_OK;
    snap_frame_result = INS_NOT_READY;
    snap_requests = 0U;
    snap_releases = 0U;
    snap_stride = 4U;
    console_init(&storage, machine, NULL, NULL, NULL);
    app_uart_output[0] = '\0';
}

static void run_snap_command(void)
{
    strcpy(app_uart_line, "snap");
    console_process();
}

static void test_snap_prints_preview_before_releasing_frame(void)
{
    inspection_t machine;
    init_snap_console(&machine);
    run_snap_command();
    TEST_ASSERT_TRUE(console_snapshot_active());
    TEST_ASSERT_EQUAL_UINT(1U, snap_requests);
    console_process();
    TEST_ASSERT_EQUAL_STRING("", app_uart_output);

    snap_frame_result = INS_OK;
    console_process();
    TEST_ASSERT_EQUAL_STRING("snap: 2 x 2 RGB565\r\n", app_uart_output);
    TEST_ASSERT_EQUAL_UINT(0U, snap_releases);

    console_process();
    TEST_ASSERT_EQUAL_STRING("snap: 2 x 2 RGB565\r\n @\r\nverifeye:/$ ", app_uart_output);
    TEST_ASSERT_FALSE(console_snapshot_active());
    TEST_ASSERT_EQUAL_UINT(1U, snap_releases);
}

static void test_snap_rejects_busy_camera_and_releases_invalid_frame(void)
{
    inspection_t machine;
    init_snap_console(&machine);
    snap_request_result = INS_BUSY;
    run_snap_command();
    TEST_ASSERT_EQUAL_STRING("snap: BUSY\r\nverifeye:/$ ", app_uart_output);
    TEST_ASSERT_FALSE(console_snapshot_active());
    TEST_ASSERT_EQUAL_UINT(0U, snap_releases);

    app_uart_output[0] = '\0';
    snap_request_result = INS_OK;
    snap_frame_result = INS_OK;
    snap_stride = 1U;
    run_snap_command();
    console_process();
    TEST_ASSERT_EQUAL_STRING("snap: INVALID_FRAME\r\nverifeye:/$ ", app_uart_output);
    TEST_ASSERT_FALSE(console_snapshot_active());
    TEST_ASSERT_EQUAL_UINT(1U, snap_releases);
}

static void test_stats_reports_and_resets_inspection_metrics(void)
{
    static const inspection_services_t services = {
        .camera_available = true, .inference_available = true,
    };
    storage_result_t storage = STORAGE_OK;
    inspection_t machine = {
        .services = &services,
        .metrics = {.sequence = 3U, .capture_us = 140000U, .preprocess_us = 29000U,
                    .inference_us = 867000U, .cycle_ms = 1120U,
                    .vsync_dma_us = 87000U, .camera_timing_valid = true,
                    .available = true, .inference_timed = true},
    };
    console_init(&storage, &machine, NULL, NULL, NULL);
    app_uart_output[0] = '\0';
    strcpy(app_uart_line, "stats");
    console_process();
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "inspection_metrics=OK"));
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output,
        "seq=3 capture_us=140000 preprocess_us=29000 inference_us=867000 cycle_ms=1120 vsync_dma_us=87000"));

    machine.metrics.inference_timed = false;
    machine.metrics.camera_timing_valid = false;
    app_uart_output[0] = '\0';
    strcpy(app_uart_line, "stats");
    console_process();
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "preprocess_us=NA inference_us=NA"));
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "vsync_dma_us=NA"));

    app_uart_output[0] = '\0';
    strcpy(app_uart_line, "stats reset");
    console_process();
    TEST_ASSERT_FALSE(machine.metrics.available);
    TEST_ASSERT_EQUAL_UINT32(0U, machine.metrics.sequence);

    app_uart_output[0] = '\0';
    strcpy(app_uart_line, "stats");
    console_process();
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "inspection_metrics=EMPTY"));
    TEST_ASSERT_NULL(strstr(app_uart_output, "capture_us="));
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

static void test_app_calibration_light_is_temporary(void)
{
    TEST_ASSERT_TRUE(app_init());
    TEST_ASSERT_EQUAL_UINT8(0U, app_percent);
    submit_uart_command("light on");
    TEST_ASSERT_EQUAL_UINT8(25U, app_percent);
    submit_uart_command("light 37");
    TEST_ASSERT_EQUAL_UINT8(37U, app_percent);
    submit_uart_command("light 100");
    TEST_ASSERT_EQUAL_UINT8(100U, app_percent);
    submit_uart_command("light 101");
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "Usage: light"));
    TEST_ASSERT_EQUAL_UINT8(100U, app_percent);
    submit_uart_command("light -1");
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "Usage: light"));
    TEST_ASSERT_EQUAL_UINT8(100U, app_percent);
    submit_uart_command("light 0");
    TEST_ASSERT_EQUAL_UINT8(0U, app_percent);
    submit_uart_command("light on");
    submit_uart_command("light off");
    TEST_ASSERT_EQUAL_UINT8(0U, app_percent);
    submit_uart_command("light on extra");
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "Usage: light"));
    TEST_ASSERT_EQUAL_UINT8(0U, app_percent);

    app_failure = FAIL_BRIGHTNESS;
    submit_uart_command("light on");
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "light: IO_ERROR"));
    app_failure = FAIL_NONE;
    submit_uart_command("light on");
    app_button_edge(true, true, 16100U);
    app_process(16130U);
    TEST_ASSERT_EQUAL_UINT8(25U, app_percent);
    app_button_edge(true, false, 16131U);
    app_process(16161U);
    TEST_ASSERT_EQUAL_UINT8(100U, app_percent);
    submit_uart_command("light on");
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "requires IDLE in MANUAL mode"));

    TEST_ASSERT_TRUE(app_init());
    submit_uart_command("light on");
    app_button_edge(false, true, 16200U);
    app_process(16230U);
    TEST_ASSERT_EQUAL_UINT8(25U, app_percent);
    submit_uart_command("status");
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "error=ERR_CAMERA_UNAVAILABLE"));
}

static void test_app_beam_thresholds_apply_only_under_calibrated_light(void)
{
    TEST_ASSERT_TRUE(app_init());
    app_adc_value = 1300U;
    submit_uart_command("status");
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "beam=UNCALIBRATED"));

    app_adc_value = 2500U;
    submit_uart_command("light 50");
    TEST_ASSERT_EQUAL_UINT8(50U, app_percent);
    submit_uart_command("status");
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "beam=UNKNOWN"));
    app_adc_value = 2200U;
    app_process(16003U);
    submit_uart_command("status");
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "beam=CLEAR"));
    app_adc_value = 2999U;
    app_process(16005U);
    submit_uart_command("status");
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "beam=CLEAR"));

    app_adc_value = 3000U;
    app_process(16007U);
    submit_uart_command("status");
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "beam=BLOCKED"));
    app_adc_value = 2201U;
    app_process(16009U);
    submit_uart_command("status");
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "beam=BLOCKED"));
    app_adc_value = 2200U;
    app_process(16011U);
    submit_uart_command("status");
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "beam=CLEAR"));

    submit_uart_command("light 37");
    submit_uart_command("status");
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "beam=UNCALIBRATED"));
    submit_uart_command("light 50");
    app_button_edge(true, true, 16101U);
    app_process(16131U);
    app_button_edge(true, false, 16132U);
    app_process(16162U);
    app_uart_output[0] = '\0';
    strcpy(app_uart_line, "status");
    app_process(16164U);
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "mode=AUTO"));
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "beam=UNCALIBRATED"));
    TEST_ASSERT_EQUAL_UINT8(100U, app_percent);
}

static void test_auto_shared_led_waits_for_a_clear_beam(void)
{
    TEST_ASSERT_TRUE(app_init());
    app_adc_value = 4090U;
    app_button_edge(true, true, 10U);
    app_process(40U);
    app_button_edge(true, false, 41U);
    app_process(71U);
    TEST_ASSERT_EQUAL_UINT8(100U, app_percent);
    app_process(170U);
    TEST_ASSERT_NULL(strstr(app_log, "ERR_CAMERA_UNAVAILABLE"));
    app_process(171U);
    TEST_ASSERT_EQUAL_UINT(0U, app_sort_writes);
    app_adc_value = 1280U;
    app_process(173U);
    app_adc_value = 4050U;
    app_process(175U);
    app_process(215U);
    expect_log("state=FAULT mode=AUTO error=ERR_CAMERA_UNAVAILABLE");
    app_process(217U);
    TEST_ASSERT_EQUAL_UINT(1U, app_sort_writes);
    TEST_ASSERT_EQUAL_UINT8(100U, app_percent);
    TEST_ASSERT_EQUAL_UINT16(80U, app_angle);
}

static void test_auto_shared_led_rejects_override_and_turns_off_on_manual(void)
{
    TEST_ASSERT_TRUE(app_init());
    app_adc_value = 1300U;
    app_button_edge(true, true, 16010U);
    app_process(16040U);
    app_button_edge(true, false, 16041U);
    app_process(16071U);
    TEST_ASSERT_EQUAL_UINT8(100U, app_percent);
    strcpy(app_uart_line, "light off");
    app_uart_output[0] = '\0';
    app_process(16073U);
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "requires IDLE in MANUAL"));
    TEST_ASSERT_EQUAL_UINT8(100U, app_percent);

    app_button_edge(true, true, 16100U);
    app_process(16130U);
    app_button_edge(true, false, 16131U);
    app_process(16161U);
    TEST_ASSERT_EQUAL_UINT8(0U, app_percent);
    expect_log("state=IDLE mode=MANUAL error=NONE");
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
    TEST_ASSERT_EQUAL_UINT16(80U, app_angle);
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
    RUN_TEST(test_measurement_window_reports_wraparound_and_reaction);
    RUN_TEST(test_measurement_window_ignores_operations_started_before_it);
    RUN_TEST(test_measurement_reports_rtos_task_deltas_and_memory);
    RUN_TEST(test_console_routes_control_to_the_app_and_handles_echo_locally);
    RUN_TEST(test_app_initializes_and_reports_verified_checks);
    RUN_TEST(test_app_rejects_failed_initialization);
    RUN_TEST(test_app_reports_device_errors_without_stopping_other_checks);
    RUN_TEST(test_app_reports_failed_adc_read_at_startup);
    RUN_TEST(test_app_schedules_adc_and_uses_buttons_for_inspection);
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
    RUN_TEST(test_snap_prints_preview_before_releasing_frame);
    RUN_TEST(test_snap_rejects_busy_camera_and_releases_invalid_frame);
    RUN_TEST(test_stats_reports_and_resets_inspection_metrics);
    RUN_TEST(test_app_console_prompt_after_enter_and_file_end);
    RUN_TEST(test_app_calibration_light_is_temporary);
    RUN_TEST(test_app_beam_thresholds_apply_only_under_calibrated_light);
    RUN_TEST(test_auto_shared_led_waits_for_a_clear_beam);
    RUN_TEST(test_auto_shared_led_rejects_override_and_turns_off_on_manual);
    RUN_TEST(test_camera_boot_request_and_processing_order);
    RUN_TEST(test_camera_init_failure_is_nonfatal_and_diagnosed);
    RUN_TEST(test_camera_mode_failure_prevents_capture);
    RUN_TEST(test_camera_terminal_reports_once_per_sequence);
    return UNITY_END();
}
