#include "app_fakes.h"
#include "storage.h"
#include "servo.h"
#include "photoresistor.h"
#include "button.h"
#include "backlight.h"
#include "w25q64.h"
#include "ov5640.h"
#include "platform_servo.h"
#include "platform_adc.h"
#include "platform_buttons.h"
#include "platform_leds.h"
#include "platform_motor.h"
#include "platform_perf.h"
#include "platform_rtos.h"
#include "platform_backlight.h"
#include "platform_flash.h"
#include "platform_camera.h"
#include "platform_uart.h"
#include <stdarg.h>
#include <string.h>
volatile camera_debug_t g_camera_debug;
ve_result_t app_capture_init_result, app_bars_result;
unsigned app_capture_inits, app_bars_calls, app_capture_requests;
unsigned app_capture_polls, app_diagnostic_polls;
unsigned app_call_order, app_capture_order, app_diagnostic_order, app_buttons_order;
bool app_capture_prerequisites, app_camera_powered;
enum app_failure app_failure;
char app_log[32768];
unsigned app_adc_reads, app_flash_reads, app_camera_reads, app_led_calls;
unsigned app_flash_mutations, app_sort_writes;
const char *app_sort_error;
unsigned app_storage_init_calls, app_storage_provision_calls;
storage_result_t app_provision_result, app_check_result, app_cat_read_result;
unsigned app_check_calls, app_cat_close_calls;
char app_written_path[128], app_written_text[128];
static bool app_cat_sent;
bool app_uart_blank_line, app_cat_no_newline;
static unsigned directory_kind, directory_index;
static bool settings_saved;
static inspection_config_t saved_settings;
storage_result_t app_storage_result;
storage_result_t app_remount_result;
unsigned app_storage_remount_calls;
uint16_t app_angle, app_adc_value;
uint8_t app_percent;
bool app_trigger, app_mode, app_photo_ok, app_echo_ok;
bool app_motor_enabled;
static bool motor_stop_latched, motor_stop_pending;
static platform_motor_stop_t motor_stop_event;
uint32_t app_perf_ms, app_perf_cycles;
platform_rtos_stats_t app_rtos_stats;
platform_rtos_overhead_t app_rtos_overhead;
bool app_rtos_trace_enabled;
char app_uart_line[128], app_uart_output[1024];
unsigned app_uart_write_calls, app_uart_fail_at;
bool app_log_write_ok;
static const uint8_t pattern[] = {0xDE, 0xAD, 0xBE, 0xEF, 1, 2, 3, 4};
void app_log_clear(void) { app_log[0] = '\0'; }

void app_fakes_reset(void)
{
    app_failure = FAIL_NONE;
    g_camera_debug = (camera_debug_t){0};
    app_capture_init_result = app_bars_result = VE_OK;
    app_capture_inits = app_bars_calls = app_capture_requests = 0;
    app_capture_polls = app_diagnostic_polls = 0;
    app_call_order = app_capture_order = app_diagnostic_order = app_buttons_order = 0;
    app_capture_prerequisites = app_camera_powered = false;
    app_log_clear();
    app_adc_reads = 0;
    app_adc_value = 2620U;
    app_flash_reads = 0;
    app_flash_mutations = 0;
    app_sort_writes = 0;
    app_sort_error = NULL;
    app_storage_init_calls = 0;
    app_storage_provision_calls = 0;
    app_provision_result = STORAGE_OK;
    app_check_result = STORAGE_OK;
    app_cat_read_result = STORAGE_OK;
    app_check_calls = 0;
    app_cat_close_calls = 0;
    directory_kind = 0U;
    directory_index = 0U;
    app_written_path[0] = '\0';
    app_written_text[0] = '\0';
    app_cat_sent = false;
    app_storage_result = STORAGE_OK;
    settings_saved = false;
    app_remount_result = STORAGE_OK;
    app_storage_remount_calls = 0U;
    app_camera_reads = 0;
    app_led_calls = 0;
    app_angle = 0;
    app_percent = 0;
    app_trigger = false;
    app_mode = false;
    app_motor_enabled = false;
    motor_stop_latched = motor_stop_pending = false;
    app_perf_ms = app_perf_cycles = 0U;
    app_rtos_stats = (platform_rtos_stats_t){0};
    app_rtos_overhead = (platform_rtos_overhead_t){0};
    app_rtos_trace_enabled = false;
    app_photo_ok = true;
    app_echo_ok = true;
    app_uart_line[0] = '\0';
    app_uart_output[0] = '\0';
    app_uart_write_calls = 0;
    app_uart_fail_at = 0;
    app_log_write_ok = true;
    app_uart_blank_line = false;
    app_cat_no_newline = false;
}

int test_printf(const char* format, ...)
{
    size_t used = strlen(app_log);
    va_list args;
    va_start(args, format);
    int result = vsnprintf(app_log + used, sizeof(app_log) - used, format, args);
    va_end(args);
    return result;
}

int test_fflush(FILE* stream)
{
    (void)stream;
    return 0;
}

storage_result_t storage_init(w25q64_t *d)
{
    (void)d;
    ++app_storage_init_calls;
    return app_storage_result;
}

storage_result_t storage_provision(void)
{
    ++app_storage_provision_calls;
    return app_provision_result;
}

storage_result_t storage_remount(void)
{
    ++app_storage_remount_calls;
    return app_remount_result;
}

storage_result_t storage_reformat(void)
{
    return storage_provision();
}

storage_result_t storage_load_settings(inspection_config_t *config)
{
    if (!settings_saved) { return STORAGE_NOT_FOUND; }
    *config = saved_settings;
    config->sensor_calibrated = false;
    return STORAGE_OK;
}

storage_result_t storage_save_settings(const inspection_config_t *config)
{
    if (app_check_result != STORAGE_OK) { return app_check_result; }
    saved_settings = *config;
    settings_saved = true;
    return STORAGE_OK;
}

storage_result_t storage_append_sort(const storage_sort_record_t *record)
{
    ++app_sort_writes;
    app_sort_error = record->error_name;
    return app_check_result;
}

storage_result_t storage_save_defect(const storage_rgb565_frame_t *frame)
{
    (void)frame;
    return app_check_result;
}

storage_result_t storage_write_check(void)
{
    ++app_check_calls;
    return app_check_result;
}

storage_result_t storage_write_text(const char *path, const char *text)
{
    snprintf(app_written_path, sizeof(app_written_path), "%s", path);
    snprintf(app_written_text, sizeof(app_written_text), "%s", text);
    return app_check_result;
}

storage_result_t storage_append_text(const char *path, const char *text)
{
    return storage_write_text(path, text);
}

storage_result_t platform_storage_mkdir(const char *path)
{
    return storage_write_text(path, "");
}

storage_result_t platform_storage_remove_file(const char *path)
{
    return storage_write_text(path, "");
}

storage_result_t platform_storage_remove_empty_dir(const char *path)
{
    return storage_write_text(path, "");
}

storage_result_t platform_storage_publish_file(const char *from, const char *to)
{
    return storage_write_text(from, to);
}

bool platform_storage_mounted(void) { return app_storage_result == STORAGE_OK; }
bool platform_storage_read_only(void) { return false; }

platform_uart_stats_t platform_uart_get_stats(void)
{
    return (platform_uart_stats_t){0};
}

void platform_uart_reset_stats(void)
{
}

storage_result_t platform_storage_open(const char *path, storage_open_mode_t mode)
{
    app_cat_sent = false;
    return mode == STORAGE_READ && strcmp(path, "/logs/check.txt") == 0
        ? STORAGE_OK : STORAGE_NOT_FOUND;
}

storage_result_t platform_storage_read(void *buffer, size_t capacity, size_t *count)
{
    static const char message[] = "VerifEye LittleFS persistence check\r\n";
    *count = 0U;
    if (app_cat_read_result != STORAGE_OK) { return app_cat_read_result; }
    const size_t length = sizeof(message) - 1U - (app_cat_no_newline ? 2U : 0U);
    if (!app_cat_sent && capacity >= length)
    {
        *count = length;
        memcpy(buffer, message, *count);
        app_cat_sent = true;
    }
    return STORAGE_OK;
}

storage_result_t platform_storage_close(void)
{
    ++app_cat_close_calls;
    return STORAGE_OK;
}

storage_result_t platform_storage_dir_open(const char *path)
{
    if (strcmp(path, "/") == 0) { directory_kind = 1U; }
    else if (strcmp(path, "/logs") == 0) { directory_kind = 2U; }
    else if (strcmp(path, "/defects") == 0) { directory_kind = 3U; }
    else { return STORAGE_NOT_FOUND; }
    directory_index = 0U;
    return STORAGE_OK;
}

storage_result_t platform_storage_dir_next(storage_entry_t *entry, bool *end)
{
    if (directory_kind == 0U) { return STORAGE_NOT_MOUNTED; }
    *entry = (storage_entry_t){0};
    *end = false;
    switch (directory_index++)
    {
    case 0U: strcpy(entry->name, "."); break;
    case 1U: strcpy(entry->name, ".."); break;
    case 2U:
        if (directory_kind == 1U)
        {
            strcpy(entry->name, "logs");
            entry->directory = true;
        }
        else if (directory_kind == 2U)
        {
            strcpy(entry->name, "mydata.txt");
            entry->size = 20U;
        }
        else { *end = true; }
        break;
    default: *end = true; break;
    }
    return STORAGE_OK;
}

storage_result_t platform_storage_dir_close(void)
{
    directory_kind = 0U;
    return STORAGE_OK;
}

const char *storage_result_text(storage_result_t r)
{
    switch (r) {
    case STORAGE_OK: return "OK";
    case STORAGE_CORRUPT: return "UNFORMATTED_OR_CORRUPT";
    case STORAGE_NO_SPACE: return "NO_SPACE";
    case STORAGE_NOT_FOUND: return "NOT_FOUND";
    case STORAGE_EXISTS: return "EXISTS";
    case STORAGE_INVALID: return "INVALID";
    default: return "IO_ERROR";
    }
}

bool servo_init(servo_t* d, servo_set_pulse_fn fn)
{
    d->set_pulse = fn;
    return app_failure != FAIL_SERVO_INIT;
}

bool servo_set_angle(servo_t* d, uint16_t angle)
{
    (void)d;
    app_angle = angle;
    return app_failure != FAIL_ANGLE;
}

bool platform_servo_start(void) { return app_failure != FAIL_SERVO_START; }
void platform_servo_set_pulse_us(uint16_t v) { (void)v; }
bool photoresistor_init(photoresistor_t* d, photoresistor_read_fn fn, uint16_t ref)
{
    d->read_raw = fn;
    d->vref_mv = ref;
    return app_failure != FAIL_PHOTO_INIT;
}

bool photoresistor_read(photoresistor_t* d, uint16_t* raw, uint16_t* mv)
{
    (void)d;
    app_adc_reads++;
    if (!app_photo_ok)return false;
    *raw = app_adc_value;
    *mv = 2111;
    return true;
}

bool platform_adc_read_raw(uint16_t* raw)
{
    *raw = 2620;
    return true;
}

bool backlight_init(backlight_t* d, backlight_set_pulse_fn fn, uint32_t period)
{
    d->set_pulse = fn;
    d->period_ticks = period;
    return app_failure != FAIL_BACKLIGHT_INIT;
}

bool backlight_set_percent(backlight_t* d, uint8_t percent)
{
    (void)d;
    app_percent = percent;
    return app_failure != FAIL_BRIGHTNESS;
}

bool platform_backlight_start(void) { return app_failure != FAIL_BACKLIGHT_START; }
uint32_t platform_backlight_get_period_ticks(void) { return 1001; }
void platform_backlight_set_pulse_ticks(uint32_t v) { (void)v; }

static platform_button_event_t trigger_event, mode_event;

void platform_buttons_init(platform_button_event_t *trigger,
                           platform_button_event_t *mode)
{
    trigger_event = (platform_button_event_t){.pressed = app_trigger};
    mode_event = (platform_button_event_t){.pressed = app_mode};
    *trigger = trigger_event;
    *mode = mode_event;
}

void app_button_edge(bool mode, bool pressed, uint32_t now_ms)
{
    platform_button_event_t *event = mode ? &mode_event : &trigger_event;
    if (!pressed && event->pressed && now_ms - event->changed_at_ms >= PLATFORM_BUTTON_DEBOUNCE_MS)
    {
        event->completed_press = true;
        event->completed_press_at_ms = event->changed_at_ms;
        event->completed_press_at_cycles = event->changed_at_cycles;
    }
    event->changed = true;
    event->pressed = pressed;
    event->changed_at_ms = now_ms;
    event->changed_at_cycles = now_ms * 1000U;
}

void platform_buttons_take_events(platform_button_event_t *trigger,
                                  platform_button_event_t *mode)
{
    app_buttons_order = ++app_call_order;
    *trigger = trigger_event;
    *mode = mode_event;
    trigger_event.changed = false;
    mode_event.changed = false;
    trigger_event.completed_press = false;
    mode_event.completed_press = false;
}

void platform_leds_set(bool pass,bool busy,bool alarm)
{
    (void)pass;
    (void)busy;
    (void)alarm;
    app_led_calls++;
}

void platform_motor_set_enabled(bool enabled)
{
    app_motor_enabled = enabled && !motor_stop_latched;
}

void platform_motor_latch_stop(uint32_t edge_ms, uint32_t edge_cycles)
{
    if (motor_stop_latched) { return; }
    motor_stop_latched = motor_stop_pending = true;
    app_motor_enabled = false;
    motor_stop_event = (platform_motor_stop_t){edge_ms, edge_cycles, app_perf_ms, app_perf_cycles};
}

bool platform_motor_take_stop(platform_motor_stop_t *event)
{
    if (!motor_stop_pending) { return false; }
    *event = motor_stop_event;
    motor_stop_pending = false;
    return true;
}

void platform_motor_acknowledge_stop(void)
{
    if (!motor_stop_pending) { motor_stop_latched = false; }
}

bool w25q64_init(w25q64_t* d, const w25q64_ops_t* io)
{
    d->ops = *io;
    return app_failure != FAIL_FLASH_INIT;
}

bool w25q64_read_id(w25q64_t* d, uint32_t* id)
{
    (void)d;
    app_flash_reads++;
    *id = app_failure == FAIL_FLASH_ID_VALUE ? 0xFFFFFF : 0xEF4017;
    return app_failure != FAIL_FLASH_ID_READ;
}

bool w25q64_erase_sector(w25q64_t* d, uint32_t a)
{
    ++app_flash_mutations;
    (void)d;
    (void)a;
    return app_failure != FAIL_ERASE;
}

bool w25q64_program_page(w25q64_t* d, uint32_t a, const uint8_t* v, size_t n)
{
    ++app_flash_mutations;
    (void)d;
    (void)a;
    (void)v;
    (void)n;
    return app_failure != FAIL_PROGRAM;
}

bool w25q64_read(w25q64_t* d, uint32_t a, uint8_t* v, size_t n)
{
    (void)d;
    (void)a;
    if (app_failure == FAIL_READ)return false;
    memcpy(v, pattern, n);
    if (app_failure == FAIL_COMPARE)v[0] ^= 1;
    return true;
}

const w25q64_ops_t* platform_flash_get_ops(void)
{
    static const w25q64_ops_t io = {0};
    return &io;
}

bool ov5640_init(ov5640_t* d, const ov5640_ops_t* io)
{
    d->ops = *io;
    return app_failure != FAIL_CAMERA_INIT;
}

bool ov5640_read_id(ov5640_t* d, uint16_t* id)
{
    (void)d;
    app_camera_reads++;
    *id = app_failure == FAIL_CAMERA_ID ? 0x1234 : 0x5640;
    return app_failure != FAIL_CAMERA_READ;
}

void platform_camera_power_on(void)
{
    app_camera_powered = true;
}

const ov5640_ops_t* platform_camera_get_ops(void)
{
    static const ov5640_ops_t io = {0};
    return &io;
}

bool platform_uart_start(void) { return app_failure != FAIL_UART_START; }
bool platform_uart_read_line(char* buffer, size_t capacity, uint32_t *received_at_cycles)
{
    if (!app_uart_line[0] && !app_uart_blank_line) { return false; }
    app_uart_blank_line = false;
    snprintf(buffer, capacity, "%s", app_uart_line);
    app_uart_line[0] = '\0';
    *received_at_cycles = app_perf_cycles;
    return true;
}

uint32_t platform_perf_cycles(void) { return app_perf_cycles; }
uint32_t platform_perf_lock(void) { return 0U; }
void platform_perf_unlock(uint32_t state) { (void)state; }
uint32_t platform_perf_ms(void) { return app_perf_ms; }
uint32_t platform_perf_clock_hz(void) { return 1000000U; }
bool platform_rtos_snapshot(platform_rtos_stats_t *stats)
{
    if (app_rtos_stats.count == 0U) { return false; }
    *stats = app_rtos_stats;
    return true;
}
void platform_rtos_measure_begin(bool trace) { app_rtos_trace_enabled = trace; }
void platform_rtos_measure_end(platform_rtos_overhead_t *overhead) { *overhead = app_rtos_overhead; }
platform_rtos_trace_event_t platform_rtos_trace_event(uint32_t index)
{
    return (platform_rtos_trace_event_t){.offset_cycles = index * 42U, .task_id = index + 2U};
}
platform_perf_memory_t platform_perf_memory(void)
{
    return (platform_perf_memory_t){.stack_used = 200U, .stack_reserved = 4096U};
}

bool platform_uart_write(const char* text)
{
    return platform_uart_write_bytes(text, strlen(text));
}

bool platform_uart_write_bytes(const void *data, size_t size)
{
    app_uart_write_calls++;
    if (!app_echo_ok || app_uart_write_calls == app_uart_fail_at)return false;
    size_t used = strlen(app_uart_output);
    if (size >= sizeof(app_uart_output) - used) { return false; }
    memcpy(app_uart_output + used, data, size);
    app_uart_output[used + size] = '\0';
    return true;
}

bool platform_uart_log_write_bytes(const void *data, size_t size)
{
    size_t used = strlen(app_log);
    if (!app_log_write_ok || size >= sizeof(app_log) - used) { return false; }
    memcpy(app_log + used, data, size);
    app_log[used + size] = '\0';
    return true;
}

ve_result_t camera_service_init(void)
{
    app_capture_inits++;
    app_capture_prerequisites = app_camera_powered && app_camera_reads > 0;
    g_camera_debug.state = app_capture_init_result == VE_OK ? CAMERA_IDLE : CAMERA_FAILED;
    return app_capture_init_result;
}
ve_result_t camera_service_set_color_bars(bool enabled)
{
    app_bars_calls++;
    g_camera_debug.color_bars = enabled;
    return app_bars_result;
}
void camera_service_process(void)
{
    app_capture_polls++;
    app_capture_order = ++app_call_order;
}
void camera_diagnostic_process(void)
{
    app_diagnostic_polls++;
    app_diagnostic_order = ++app_call_order;
    if (g_camera_debug.command == CAMERA_DEBUG_CAPTURE)
    {
        app_capture_requests++;
        g_camera_debug.sequence++;
        g_camera_debug.state = CAMERA_CAPTURING;
        g_camera_debug.command_result = VE_OK;
    }
    g_camera_debug.command = 0;
}
