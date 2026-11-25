#include "app.h"
#include "app_fakes.h"
#include "inspection.h"
#include "unity.h"

#include <string.h>

void setUp(void)
{
    app_fakes_reset();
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
    TEST_ASSERT_EQUAL_UINT16(90U, app_angle);
    app_process(149U);
    TEST_ASSERT_EQUAL_UINT(0U, app_sort_writes);
    for (uint32_t now = 150U; now <= 154U; ++now) { app_process(now); }
    TEST_ASSERT_EQUAL_UINT(1U, app_sort_writes);
    TEST_ASSERT_EQUAL_UINT16(45U, app_angle);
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
    TEST_ASSERT_EQUAL_UINT16(45U, app_angle);
    TEST_ASSERT_EQUAL_UINT8(100U, app_percent);
    app_process(453U);
    TEST_ASSERT_EQUAL_UINT16(90U, app_angle);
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
    TEST_ASSERT_EQUAL_UINT16(90U, app_angle);
}

static void manual_jam_keeps_light_until_trigger_recovers_with_clear_beam(void)
{
    app_adc_value = 4095U;
    run_first_sort();
    app_process(2654U);
    TEST_ASSERT_NOT_NULL(strstr(app_log, "state=FAULT mode=MANUAL error=ERR_CONVEYOR_JAM"));
    TEST_ASSERT_EQUAL_UINT16(45U, app_angle);
    TEST_ASSERT_EQUAL_UINT8(100U, app_percent);

    app_button_edge(false, false, 2660U);
    app_process(2690U);
    press_trigger(2700U);
    TEST_ASSERT_EQUAL_UINT16(45U, app_angle);

    app_button_edge(false, false, 2731U);
    app_process(2761U);
    app_adc_value = 1300U;
    press_trigger(2770U);
    TEST_ASSERT_EQUAL_UINT16(90U, app_angle);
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
    TEST_ASSERT_FALSE(app_motor_enabled);
    TEST_ASSERT_EQUAL_UINT8(69U, app_percent);

    app_adc_value = 1400U;
    app_process(282U);
    TEST_ASSERT_EQUAL_UINT16(90U, app_angle);
    app_process(283U);
    TEST_ASSERT_EQUAL_UINT8(69U, app_percent);
    app_process(284U);
    TEST_ASSERT_EQUAL_UINT8(100U, app_percent);

    for (uint32_t now = 285U; now <= 287U; ++now) { app_process(now); }
    TEST_ASSERT_EQUAL_UINT(1U, app_sort_writes);
    TEST_ASSERT_EQUAL_UINT16(45U, app_angle);
    app_process(383U);
    TEST_ASSERT_EQUAL_UINT16(45U, app_angle);

    app_adc_value = 4095U;
    app_process(384U);
    TEST_ASSERT_EQUAL_UINT16(45U, app_angle);
    app_process(585U);
    TEST_ASSERT_FALSE(app_motor_enabled);
    app_process(586U);
    TEST_ASSERT_TRUE(app_motor_enabled);
    TEST_ASSERT_EQUAL_UINT16(45U, app_angle);
    app_adc_value = 1600U;
    app_process(588U);
    app_process(885U);
    TEST_ASSERT_EQUAL_UINT16(45U, app_angle);
    app_process(886U);
    TEST_ASSERT_EQUAL_UINT16(90U, app_angle);
    TEST_ASSERT_TRUE(app_motor_enabled);
    TEST_ASSERT_EQUAL_UINT8(100U, app_percent);
    TEST_ASSERT_EQUAL_UINT(1U, app_sort_writes);
}

static void manual_stop_survives_release_and_restores_preview_light(void)
{
    app_adc_value = 1300U;
    strcpy(app_uart_line, "light 37");
    app_process(1U);
    press_trigger(20U);
    TEST_ASSERT_EQUAL_UINT8(100U, app_percent);
    app_button_edge(true, true, 65U);
    app_button_edge(true, false, 110U);
    app_process(120U);
    TEST_ASSERT_NOT_NULL(strstr(app_log, "state=FAULT mode=MANUAL error=ERR_STOP"));
    TEST_ASSERT_EQUAL_UINT8(37U, app_percent);
    TEST_ASSERT_EQUAL_UINT16(90U, app_angle);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(manual_trigger_sorts_once_and_restores_preview_light);
    RUN_TEST(accepted_box_keeps_gate_straight);
    RUN_TEST(manual_jam_keeps_light_until_trigger_recovers_with_clear_beam);
    RUN_TEST(auto_checks_beam_only_after_normal_light_returns);
    RUN_TEST(manual_stop_survives_release_and_restores_preview_light);
    return UNITY_END();
}
