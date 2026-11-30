#include "freertos_startup.h"

#include "FreeRTOS.h"
#include "task.h"
#include "app.h"

#include <stdio.h>

#define APP_STACK_WORDS 2048U
#define ADC_STACK_WORDS 256U

static app_adc_sample_t latest_adc;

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
    if (xTaskCreate(adc_task, "ADC", ADC_STACK_WORDS, NULL,
                    tskIDLE_PRIORITY + 2U, NULL) == pdPASS &&
        xTaskCreate(app_task, "VerifEye", APP_STACK_WORDS, NULL,
                    tskIDLE_PRIORITY + 1U, NULL) == pdPASS) {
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
