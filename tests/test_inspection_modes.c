#include "app.h"
#include "app_fakes.h"
#include "inspection.h"
#include "platform_motor.h"
#include "storage_work.h"
#include "unity.h"

#include <string.h>

void setUp(void)
{
    app_fakes_reset();
    storage_work_init(NULL, NULL);
    TEST_ASSERT_TRUE(app_init());
    inspection_simulate_pass(false);
}

void tearDown(void) {}

static void press_trigger(uint32_t at_ms)
{
    app_button_edge(false, true, at_ms);
    app_process(at_ms + 30U);
}

static void run_first_sort(void)
{
    press_trigger(20U);
    TEST_ASSERT_EQUAL_UINT8(100U, app_percent);
    TEST_ASSERT_EQUAL_UINT16(80U, app_angle);
    app_process(149U);
    TEST_ASSERT_EQUAL_UINT(0U, app_sort_writes);
    for (uint32_t now = 150U; now <= 154U; ++now) { app_process(now); }
    TEST_ASSERT_EQUAL_UINT(1U, app_sort_writes);
    TEST_ASSERT_EQUAL_UINT16(20U, app_angle);
    TEST_ASSERT_FALSE(app_motor_enabled);
}

static void manual_trigger_sorts_once_and_restores_preview_light(void)
{
    app_adc_value = 1300U;
    strcpy(app_uart_line, "light 37");
    app_process(1U);
    TEST_ASSERT_EQUAL_UINT8(37U, app_percent);

    run_first_sort();
    app_process(452U);
    TEST_ASSERT_EQUAL_UINT16(20U, app_angle);
    TEST_ASSERT_EQUAL_UINT8(100U, app_percent);
    app_process(453U);
    TEST_ASSERT_EQUAL_UINT16(80U, app_angle);
    TEST_ASSERT_EQUAL_UINT8(37U, app_percent);
    app_process(500U);
    TEST_ASSERT_EQUAL_UINT(1U, app_sort_writes);
}

static void accepted_box_keeps_gate_straight(void)
{
    inspection_simulate_pass(true);
    app_adc_value = 1300U;
    press_trigger(20U);
    for (uint32_t now = 150U; now <= 154U; ++now) { app_process(now); }
    TEST_ASSERT_EQUAL_UINT(1U, app_sort_writes);
    TEST_ASSERT_EQUAL_UINT16(80U, app_angle);
}

static void manual_inspection_waits_for_a_fresh_task_sample(void)
{
    const unsigned adc_reads = app_adc_reads;
    app_adc_sample_t sample = {.sampled_ms = 50U, .raw = 1300U, .ok = true};
    app_button_edge(false, true, 20U);
    app_process_with_adc(50U, &sample);
    sample.sampled_ms = 149U;
    app_process_with_adc(150U, &sample);
    TEST_ASSERT_NULL(strstr(app_log, "ERR_SENSOR_UNCALIBRATED"));
    TEST_ASSERT_EQUAL_UINT(0U, app_sort_writes);

    for (uint32_t now = 151U; now <= 155U; ++now)
    {
        sample.sampled_ms = now;
        app_process_with_adc(now, &sample);
    }
    TEST_ASSERT_EQUAL_UINT(1U, app_sort_writes);
    TEST_ASSERT_EQUAL_UINT(adc_reads, app_adc_reads);
}

static void manual_jam_keeps_light_until_trigger_recovers_with_clear_beam(void)
{
    app_adc_value = 4095U;
    run_first_sort();
    app_process(2654U);
    TEST_ASSERT_NOT_NULL(strstr(app_log, "state=FAULT mode=MANUAL error=ERR_CONVEYOR_JAM"));
    TEST_ASSERT_EQUAL_UINT16(20U, app_angle);
    TEST_ASSERT_EQUAL_UINT8(100U, app_percent);

    app_button_edge(false, false, 2660U);
    app_process(2690U);
    press_trigger(2700U);
    TEST_ASSERT_EQUAL_UINT16(20U, app_angle);

    app_button_edge(false, false, 2731U);
    app_process(2761U);
    app_adc_value = 1300U;
    press_trigger(2770U);
    TEST_ASSERT_EQUAL_UINT16(80U, app_angle);
    TEST_ASSERT_EQUAL_UINT8(0U, app_percent);
    TEST_ASSERT_NOT_NULL(strstr(app_log, "state=IDLE mode=MANUAL error=NONE"));
}

static void auto_checks_beam_only_after_normal_light_returns(void)
{
    app_adc_value = 1600U;
    app_button_edge(true, true, 20U);
    app_process(50U);
    app_button_edge(true, false, 51U);
    app_process(81U);
    TEST_ASSERT_EQUAL_UINT8(100U, app_percent);
    TEST_ASSERT_FALSE(app_motor_enabled);
    app_process(181U);
    TEST_ASSERT_TRUE(app_motor_enabled);

    app_adc_value = 4095U;
    app_process(183U);
    app_process(222U);
    TEST_ASSERT_TRUE(app_motor_enabled);
    app_process(223U);
    TEST_ASSERT_FALSE(app_motor_enabled);
    TEST_ASSERT_EQUAL_UINT8(69U, app_percent);

    app_adc_value = 1400U;
    app_process(322U);
    TEST_ASSERT_EQUAL_UINT16(80U, app_angle);
    app_process(323U);
    TEST_ASSERT_EQUAL_UINT8(69U, app_percent);
    app_process(324U);
    TEST_ASSERT_EQUAL_UINT8(100U, app_percent);

    for (uint32_t now = 325U; now <= 327U; ++now) { app_process(now); }
    TEST_ASSERT_EQUAL_UINT(1U, app_sort_writes);
    TEST_ASSERT_EQUAL_UINT16(20U, app_angle);
    app_process(423U);
    TEST_ASSERT_EQUAL_UINT16(20U, app_angle);

    app_adc_value = 4095U;
    app_process(424U);
    TEST_ASSERT_EQUAL_UINT16(20U, app_angle);
    app_process(625U);
    TEST_ASSERT_FALSE(app_motor_enabled);
    app_process(626U);
    TEST_ASSERT_TRUE(app_motor_enabled);
    TEST_ASSERT_EQUAL_UINT16(20U, app_angle);
    app_adc_value = 1600U;
    app_process(628U);
    app_process(925U);
    TEST_ASSERT_EQUAL_UINT16(20U, app_angle);
    app_process(926U);
    TEST_ASSERT_EQUAL_UINT16(80U, app_angle);
    TEST_ASSERT_TRUE(app_motor_enabled);
    TEST_ASSERT_EQUAL_UINT8(100U, app_percent);
    TEST_ASSERT_EQUAL_UINT(1U, app_sort_writes);
}

static void tuned_jam_timeout_applies_to_next_inspection(void)
{
    strcpy(app_uart_line, "tune jam_timeout 5000");
    app_process(1U);
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "jam_timeout_ms=5000"));

    strcpy(app_uart_line, "tune jam_timeout 600");
    app_process(2U);
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "tune: OUT_OF_RANGE"));

    app_adc_value = 4095U;
    run_first_sort();
    app_process(5153U);
    TEST_ASSERT_NULL(strstr(app_log, "error=ERR_CONVEYOR_JAM"));
    app_process(5154U);
    TEST_ASSERT_NOT_NULL(strstr(app_log, "state=FAULT mode=MANUAL error=ERR_CONVEYOR_JAM"));
}

static void manual_stop_survives_release_and_restores_preview_light(void)
{
    app_adc_value = 1300U;
    strcpy(app_uart_line, "light 37");
    app_process(1U);
    press_trigger(20U);
    TEST_ASSERT_EQUAL_UINT8(100U, app_percent);
    strcpy(app_uart_line, "measure start S3");
    app_perf_ms = 55U;
    app_perf_cycles = 55000U;
    app_process(55U);
    app_perf_ms = 60U;
    app_perf_cycles = 60000U;
    app_process(60U);
    app_button_edge(true, true, 65U);
    app_button_edge(true, false, 110U);
    app_perf_ms = 120U;
    app_perf_cycles = 120000U;
    app_process(120U);
    TEST_ASSERT_NOT_NULL(strstr(app_log, "state=FAULT mode=MANUAL error=ERR_STOP"));
    TEST_ASSERT_EQUAL_UINT8(37U, app_percent);
    TEST_ASSERT_EQUAL_UINT16(80U, app_angle);
    strcpy(app_uart_line, "measure stop");
    app_process(121U);
    TEST_ASSERT_NOT_NULL(strstr(app_log, "name=stop_response n=1 min_us=55000 avg_us=55000 max_us=55000"));
}

static void fast_stop_measures_motor_cut_before_the_fsm_and_requires_ack(void)
{
    app_adc_value = 1600U;
    app_button_edge(true, true, 20U);
    app_process(50U);
    app_button_edge(true, false, 51U);
    app_process(81U);
    app_process(181U);
    TEST_ASSERT_TRUE(app_motor_enabled);

    strcpy(app_uart_line, "measure start S3");
    app_perf_cycles = 182000U;
    app_process(182U);
    app_perf_cycles = 183000U;
    app_process(183U);
    app_button_edge(true, true, 200U);
    app_perf_ms = 1000U;
    app_perf_cycles = 1000000U;
    platform_motor_latch_stop(200U, 200000U);
    TEST_ASSERT_FALSE(app_motor_enabled);

    app_perf_ms = 1250U;
    app_perf_cycles = 1250000U;
    app_process(1250U);
    TEST_ASSERT_NOT_NULL(strstr(app_log, "state=FAULT mode=AUTO error=ERR_STOP"));
    press_trigger(1260U);
    TEST_ASSERT_FALSE(app_motor_enabled);

    app_button_edge(true, false, 1300U);
    app_button_edge(false, false, 1300U);
    app_process(1330U);
    TEST_ASSERT_FALSE(app_motor_enabled);
    press_trigger(1340U);
    TEST_ASSERT_NOT_NULL(strstr(app_log, "state=IDLE mode=AUTO error=NONE"));
    app_process(1371U);
    TEST_ASSERT_TRUE(app_motor_enabled);

    strcpy(app_uart_line, "measure stop");
    app_process(1372U);
    TEST_ASSERT_NOT_NULL(strstr(app_log, "name=stop_response n=1 min_us=800000 avg_us=800000 max_us=800000"));
}

static void tuning_applies_to_next_inspection_and_rejects_unsafe_changes(void)
{
    app_adc_value = 1300U;
    strcpy(app_uart_line, "tune gate_hold 500");
    app_process(1U);
    strcpy(app_uart_line, "tune motor_release 2000");
    app_process(2U);
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "tune: OUT_OF_RANGE"));
    strcpy(app_uart_line, "tune motor_settle 150");
    app_process(3U);
    strcpy(app_uart_line, "tune motor_release 450");
    app_process(4U);
    strcpy(app_uart_line, "tune light_settle 120");
    app_process(5U);
    strcpy(app_uart_line, "tune angles 92 55 88");
    app_process(6U);
    app_uart_output[0] = '\0';
    strcpy(app_uart_line, "tune angles 88 88 88");
    app_process(7U);
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "tune: OUT_OF_RANGE"));
    app_uart_output[0] = '\0';
    strcpy(app_uart_line, "tune");
    app_process(8U);
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output,
        "gate_hold_ms=500 motor_settle_ms=150 motor_release_ms=450 light_settle_ms=120"));
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "pass_deg=92 reject_deg=55 idle_deg=88"));
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "beam_confirm_ms=40 jam_retry=1"));
    strcpy(app_uart_line, "tune beam_confirm 0");
    app_process(9U);
    strcpy(app_uart_line, "tune jam_retry 0");
    app_process(10U);
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "beam_confirm_ms=0 jam_retry=0"));
    TEST_ASSERT_EQUAL_UINT16(80U, app_angle);

    press_trigger(20U);
    strcpy(app_uart_line, "tune gate_hold 0");
    app_process(60U);
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "tune: requires IDLE in MANUAL"));
    for (uint32_t now = 165U; now < 170U; ++now) { app_process(now); }
    TEST_ASSERT_EQUAL_UINT(0U, app_sort_writes);
    for (uint32_t now = 170U; now <= 174U; ++now) { app_process(now); }
    TEST_ASSERT_EQUAL_UINT(1U, app_sort_writes);
    TEST_ASSERT_EQUAL_UINT16(55U, app_angle);
    app_process(672U);
    TEST_ASSERT_EQUAL_UINT16(55U, app_angle);
    app_process(673U);
    TEST_ASSERT_EQUAL_UINT16(88U, app_angle);
}

static void beam_tuning_and_saved_motion_settings_survive_reboot(void)
{
    strcpy(app_uart_line, "tune beam 2400 2000 high");
    app_process(1U);
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "block_adc=2400 clear_adc=2000 blocked_when=high"));
    strcpy(app_uart_line, "tune beam 2000 2400 high");
    app_process(2U);
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "tune: OUT_OF_RANGE"));
    strcpy(app_uart_line, "tune angles 92 55 88");
    app_process(3U);
    strcpy(app_uart_line, "tune jam_timeout 4000");
    app_process(4U);
    strcpy(app_uart_line, "tune save");
    app_process(5U);
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "tune save: OK"));

    app_uart_output[0] = '\0';
    strcpy(app_uart_line, "tune beam 1200 1600 low");
    app_process(6U);
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "block_adc=1200 clear_adc=1600 blocked_when=low"));
    app_check_result = STORAGE_NO_SPACE;
    strcpy(app_uart_line, "tune save");
    app_process(7U);
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "tune save: NO_SPACE"));

    TEST_ASSERT_TRUE(app_init());
    TEST_ASSERT_EQUAL_UINT16(88U, app_angle);
    app_uart_output[0] = '\0';
    strcpy(app_uart_line, "tune");
    app_process(1U);
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "jam_timeout_ms=4000"));
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "pass_deg=92 reject_deg=55 idle_deg=88"));
    TEST_ASSERT_NOT_NULL(strstr(app_uart_output, "block_adc=2400 clear_adc=2000 blocked_when=high"));
}

static void run_auto_until_failed_defect_write(storage_result_t error)
{
    app_adc_value = 1200U;
    app_button_edge(true, true, 20U);
    app_process(50U);
    app_button_edge(true, false, 51U);
    app_process(81U);
    app_process(181U);
    TEST_ASSERT_TRUE(app_motor_enabled);
    app_adc_value = 4095U;
    app_process(183U);
    app_process(223U);
    app_check_result = error;
    for (uint32_t now = 323U; now <= 327U; ++now) { app_process(now); }
    TEST_ASSERT_FALSE(app_motor_enabled);
    TEST_ASSERT_EQUAL_UINT(0U, app_sort_writes);
    TEST_ASSERT_NOT_NULL(strstr(app_log, "state=FAULT mode=AUTO error=ERR_STORAGE"));
}

static void storage_remount_keeps_fault_latched_until_trigger(void)
{
    run_auto_until_failed_defect_write(STORAGE_CORRUPT);
    TEST_ASSERT_EQUAL_UINT(1U, app_storage_remount_calls);
    TEST_ASSERT_NOT_NULL(strstr(app_log, "remount from=UNFORMATTED_OR_CORRUPT status=OK"));
    app_check_result = STORAGE_OK;
    app_adc_value = 1200U;
    app_process(390U);
    TEST_ASSERT_FALSE(app_motor_enabled);
    TEST_ASSERT_EQUAL_UINT(1U, app_sort_writes);
    TEST_ASSERT_EQUAL_STRING("ERR_STORAGE", app_sort_error);
    press_trigger(400U);
    TEST_ASSERT_NOT_NULL(strstr(app_log, "state=IDLE mode=AUTO error=NONE"));
    app_process(431U);
    TEST_ASSERT_TRUE(app_motor_enabled);
    TEST_ASSERT_EQUAL_UINT(1U, app_storage_remount_calls);
}

static void storage_remount_is_bounded_and_skips_full_flash(void)
{
    app_remount_result = STORAGE_CORRUPT;
    run_auto_until_failed_defect_write(STORAGE_IO);
    app_adc_value = 1200U;
    app_process(390U);
    press_trigger(400U);
    app_process(500U);
    TEST_ASSERT_EQUAL_UINT(1U, app_storage_remount_calls);
    TEST_ASSERT_FALSE(app_motor_enabled);

    setUp();
    run_auto_until_failed_defect_write(STORAGE_NO_SPACE);
    app_process(390U);
    TEST_ASSERT_EQUAL_UINT(0U, app_storage_remount_calls);
}

static unsigned storage_wakeups;
static void wake_storage(void) { ++storage_wakeups; }
static void run_console_job(void)
{
    storage_work_result_t completion;
    TEST_ASSERT_TRUE(storage_work_process());
    TEST_ASSERT_FALSE(storage_work_take_result(&completion));
}
static void mark_console_job(void *argument) { *(bool *)argument = true; }

static void storage_worker_serializes_records_remount_and_console_access(void)
{
    storage_work_init(wake_storage, run_console_job);
    storage_wakeups = 0U;
    const storage_sort_record_t row = {.sequence = 11U, .outcome = STORAGE_SORT_REJECT};
    const storage_rgb565_frame_t frame = {.sequence = 17U};
    storage_work_result_t completion;
    bool console_ran = false;

    TEST_ASSERT_TRUE(storage_work_submit_record(&row, &frame));
    TEST_ASSERT_FALSE(storage_work_submit_remount());
    TEST_ASSERT_FALSE(storage_work_call(mark_console_job, &console_ran));
    TEST_ASSERT_FALSE(storage_work_take_result(&completion));
    TEST_ASSERT_EQUAL_UINT(0U, app_sort_writes);
    TEST_ASSERT_FALSE(storage_work_process());
    TEST_ASSERT_EQUAL_UINT(1U, app_sort_writes);
    TEST_ASSERT_TRUE(storage_work_take_result(&completion));
    TEST_ASSERT_EQUAL(STORAGE_OK, completion.status);

    TEST_ASSERT_TRUE(storage_work_submit_remount());
    TEST_ASSERT_EQUAL_UINT(0U, app_storage_remount_calls);
    TEST_ASSERT_FALSE(storage_work_process());
    TEST_ASSERT_EQUAL_UINT(1U, app_storage_remount_calls);
    TEST_ASSERT_TRUE(storage_work_take_result(&completion));
    TEST_ASSERT_TRUE(storage_work_call(mark_console_job, &console_ran));
    TEST_ASSERT_TRUE(console_ran);
    TEST_ASSERT_EQUAL_UINT(3U, storage_wakeups);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(manual_trigger_sorts_once_and_restores_preview_light);
    RUN_TEST(accepted_box_keeps_gate_straight);
    RUN_TEST(manual_inspection_waits_for_a_fresh_task_sample);
    RUN_TEST(manual_jam_keeps_light_until_trigger_recovers_with_clear_beam);
    RUN_TEST(tuned_jam_timeout_applies_to_next_inspection);
    RUN_TEST(auto_checks_beam_only_after_normal_light_returns);
    RUN_TEST(manual_stop_survives_release_and_restores_preview_light);
    RUN_TEST(fast_stop_measures_motor_cut_before_the_fsm_and_requires_ack);
    RUN_TEST(tuning_applies_to_next_inspection_and_rejects_unsafe_changes);
    RUN_TEST(beam_tuning_and_saved_motion_settings_survive_reboot);
    RUN_TEST(storage_remount_keeps_fault_latched_until_trigger);
    RUN_TEST(storage_remount_is_bounded_and_skips_full_flash);
    RUN_TEST(storage_worker_serializes_records_remount_and_console_access);
    return UNITY_END();
}
