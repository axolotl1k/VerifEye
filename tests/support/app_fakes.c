#include "app_fakes.h"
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
uint16_t app_angle;
uint8_t app_percent;
bool app_trigger, app_mode, app_photo_ok, app_echo_ok;
char app_uart_line[128], app_uart_output[1024];
unsigned app_uart_write_calls, app_uart_fail_at;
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
    app_flash_reads = 0;
    app_camera_reads = 0;
    app_led_calls = 0;
    app_angle = 0;
    app_percent = 0;
    app_trigger = false;
    app_mode = false;
    app_photo_ok = true;
    app_echo_ok = true;
    app_uart_line[0] = '\0';
    app_uart_output[0] = '\0';
    app_uart_write_calls = 0;
    app_uart_fail_at = 0;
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
    *raw = 2620;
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
    trigger_event = (platform_button_event_t){false, app_trigger, 0U};
    mode_event = (platform_button_event_t){false, app_mode, 0U};
    *trigger = trigger_event;
    *mode = mode_event;
}

void app_button_edge(bool mode, bool pressed, uint32_t now_ms)
{
    platform_button_event_t *event = mode ? &mode_event : &trigger_event;
    *event = (platform_button_event_t){true, pressed, now_ms};
}

void platform_buttons_take_events(platform_button_event_t *trigger,
                                  platform_button_event_t *mode)
{
    app_buttons_order = ++app_call_order;
    *trigger = trigger_event;
    *mode = mode_event;
    trigger_event.changed = false;
    mode_event.changed = false;
}

void platform_leds_set(bool pass,bool busy,bool alarm)
{
    (void)pass;
    (void)busy;
    (void)alarm;
    app_led_calls++;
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
    (void)d;
    (void)a;
    return app_failure != FAIL_ERASE;
}

bool w25q64_program_page(w25q64_t* d, uint32_t a, const uint8_t* v, size_t n)
{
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
bool platform_uart_read_line(char* buffer, size_t capacity)
{
    if (!app_uart_line[0])return false;
    snprintf(buffer, capacity, "%s", app_uart_line);
    app_uart_line[0] = '\0';
    return true;
}

bool platform_uart_write(const char* text)
{
    app_uart_write_calls++;
    if (!app_echo_ok || app_uart_write_calls == app_uart_fail_at)return false;
    size_t used = strlen(app_uart_output);
    snprintf(app_uart_output + used, sizeof(app_uart_output) - used, "%s", text);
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
