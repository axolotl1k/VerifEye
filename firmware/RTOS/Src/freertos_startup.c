#include "freertos_startup.h"
#include "freertos_console.h"
#include "freertos_stats.h"
#include "freertos_storage.h"

#include "FreeRTOS.h"
#include "task.h"
#include "app.h"
#include "platform_buttons.h"
#include "platform_motor.h"
#include "platform_perf.h"
#if INFERENCE_LIVE
#include "camera_work.h"
#endif

#include <stdio.h>

#define APP_STACK_WORDS 2048U
#define ADC_STACK_WORDS 256U
#define STOP_STACK_WORDS 256U
#if INFERENCE_LIVE
#define CAMERA_STACK_WORDS 1024U
static TaskHandle_t camera_handle;

static void wake_camera(void)
{
    xTaskNotifyGive(camera_handle);
}

static void camera_task(void *argument)
{
    (void)argument;
    for (;;) {
        (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        while (camera_work_step()) { vTaskDelay(1U); }
    }
}
#endif

static app_adc_sample_t latest_adc;
static TaskHandle_t stop_handle;
static volatile uint32_t button_irq_cycles, mode_irq_cycles, probe_sent_cycles;

enum { STOP_MODE_EDGE = 1U, STOP_SWITCH_PROBE = 2U, STOP_PROBE_SAMPLES = 16U };

void freertos_mark_button_irq_entry(void) { button_irq_cycles = platform_perf_cycles(); }

void freertos_probe_context_switch(void)
{
    if (stop_handle == NULL) { return; }
    for (unsigned i = 0U; i < STOP_PROBE_SAMPLES; ++i)
    {
        probe_sent_cycles = platform_perf_cycles();
        (void)xTaskNotify(stop_handle, STOP_SWITCH_PROBE, eSetBits);
    }
}

static void wake_stop_from_isr(void)
{
    BaseType_t woken = pdFALSE;
    mode_irq_cycles = button_irq_cycles;
    (void)xTaskNotifyFromISR(stop_handle, STOP_MODE_EDGE, eSetBits, &woken);
    portYIELD_FROM_ISR(woken);
}

static void stop_task(void *argument)
{
    (void)argument;
    HAL_NVIC_SetPriority(BTN_MODE_EXTI_IRQn, configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY, 0U);
    platform_buttons_set_mode_wakeup(wake_stop_from_isr);

    bool handled = false;
    uint32_t handled_cycles = 0U;
    for (;;) {
        TickType_t wait = portMAX_DELAY;
        taskENTER_CRITICAL();
        const platform_button_event_t mode = platform_buttons_peek_mode();
        if (!mode.pressed) {
            handled = false;
        } else if (!handled || handled_cycles != mode.changed_at_cycles) {
            const uint32_t needed_ms = app_motion_cycle_active() ? PLATFORM_BUTTON_DEBOUNCE_MS
                                                               : APP_MODE_STOP_HOLD_MS;
            if (HAL_GetTick() - mode.changed_at_ms >= needed_ms) {
                platform_motor_latch_stop(mode.changed_at_ms, mode.changed_at_cycles);
                freertos_trace_stop();
                handled = true;
                handled_cycles = mode.changed_at_cycles;
            } else {
                wait = 1U;
            }
        }
        taskEXIT_CRITICAL();
        uint32_t events;
        const BaseType_t notified = xTaskNotifyWait(0U, UINT32_MAX, &events, wait);
        const uint32_t resumed = platform_perf_cycles();
        if (notified == pdTRUE && (events & STOP_MODE_EDGE) != 0U)
        {
            const uint32_t elapsed = resumed - mode_irq_cycles;
            if (elapsed <= INT32_MAX) { freertos_record_timing(RTOS_MODE_ISR_TO_TASK, elapsed); }
        }
        if (notified == pdTRUE && (events & STOP_SWITCH_PROBE) != 0U)
        {
            freertos_record_timing(RTOS_NOTIFY_SWITCH, resumed - probe_sent_cycles);
        }
    }
}

static void adc_task(void *argument)
{
    (void)argument;
    const TickType_t requested = pdMS_TO_TICKS(APP_ADC_PERIOD_MS);
    const TickType_t period = requested != 0U ? requested : 1U;
    TickType_t wake = xTaskGetTickCount();

    for (;;) {
        const app_adc_sample_t sample = app_adc_sample(HAL_GetTick());
        taskENTER_CRITICAL();
        latest_adc = sample;
        taskEXIT_CRITICAL();

        const TickType_t now = xTaskGetTickCount();
        if (now - wake >= period) { wake = now; }
        (void)xTaskDelayUntil(&wake, period);
    }
}

static void app_task(void *argument)
{
    (void)argument;
    printf("RTOS READY kernel=%s tick_hz=%lu\r\n",
           tskKERNEL_VERSION_NUMBER, (unsigned long)configTICK_RATE_HZ);
    fflush(stdout);

    for (;;) {
        taskENTER_CRITICAL();
        const app_adc_sample_t sample = latest_adc;
        taskEXIT_CRITICAL();
        app_process_with_adc(HAL_GetTick(), &sample);
        vTaskDelay(1U);
    }
}

void freertos_start(void)
{
#if INFERENCE_LIVE
    if (xTaskCreate(camera_task, "Camera", CAMERA_STACK_WORDS, NULL,
                    tskIDLE_PRIORITY + 1U, &camera_handle) != pdPASS) { return; }
    camera_work_init(wake_camera);
#endif
    if (freertos_storage_start() && freertos_console_start() &&
        xTaskCreate(stop_task, "STOP", STOP_STACK_WORDS, NULL,
                    tskIDLE_PRIORITY + 4U, &stop_handle) == pdPASS &&
        xTaskCreate(adc_task, "ADC", ADC_STACK_WORDS, NULL,
                    tskIDLE_PRIORITY + 3U, NULL) == pdPASS &&
        xTaskCreate(app_task, "VerifEye", APP_STACK_WORDS, NULL,
                    tskIDLE_PRIORITY + 2U, NULL) == pdPASS) {
        vTaskStartScheduler();
    }
}

void vApplicationMallocFailedHook(void)
{
    Error_Handler();
}

void vApplicationStackOverflowHook(TaskHandle_t task, char *task_name)
{
    (void)task;
    (void)task_name;
    Error_Handler();
}
