#ifndef APP_FAKES_H
#define APP_FAKES_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include "platform_rtos.h"
#include "platform_storage.h"
#include "camera_service.h"
enum app_failure {
    FAIL_NONE, FAIL_FLASH_INIT, FAIL_CAMERA_INIT, FAIL_SERVO_INIT,
    FAIL_PHOTO_INIT, FAIL_BACKLIGHT_INIT, FAIL_BRIGHTNESS,
    FAIL_BACKLIGHT_START, FAIL_ANGLE, FAIL_SERVO_START,
    FAIL_FLASH_ID_READ, FAIL_FLASH_ID_VALUE, FAIL_ERASE, FAIL_PROGRAM,
    FAIL_READ, FAIL_COMPARE, FAIL_CAMERA_READ, FAIL_CAMERA_ID, FAIL_UART_START
};
extern enum app_failure app_failure;
extern char app_log[32768];
extern unsigned app_adc_reads, app_flash_reads, app_camera_reads, app_led_calls;
extern unsigned app_flash_mutations, app_sort_writes;
extern const char *app_sort_error;
extern unsigned app_storage_init_calls, app_storage_provision_calls;
extern storage_result_t app_provision_result, app_check_result;
extern storage_result_t app_cat_read_result;
extern unsigned app_check_calls, app_cat_close_calls;
extern char app_written_path[128], app_written_text[128];
extern storage_result_t app_storage_result;
extern storage_result_t app_remount_result;
extern unsigned app_storage_remount_calls;
extern uint16_t app_angle, app_adc_value;
extern bool app_motor_enabled;
extern uint32_t app_perf_ms, app_perf_cycles;
extern platform_rtos_stats_t app_rtos_stats;
extern platform_rtos_overhead_t app_rtos_overhead;
extern bool app_rtos_trace_enabled;
extern uint8_t app_percent;
extern bool app_trigger, app_mode, app_photo_ok, app_echo_ok;
extern char app_uart_line[128], app_uart_output[1024];
extern bool app_uart_blank_line, app_cat_no_newline;
extern unsigned app_uart_write_calls, app_uart_fail_at;
extern bool app_log_write_ok;
extern ve_result_t app_capture_init_result, app_bars_result;
extern unsigned app_capture_inits, app_bars_calls, app_capture_requests;
extern unsigned app_capture_polls, app_diagnostic_polls;
extern unsigned app_call_order, app_capture_order, app_diagnostic_order, app_buttons_order;
extern bool app_capture_prerequisites, app_camera_powered;
void app_fakes_reset(void);
void app_log_clear(void);
int test_printf(const char *format, ...);
int test_fflush(FILE *stream);
void app_button_edge(bool mode, bool pressed, uint32_t now_ms);

#endif
