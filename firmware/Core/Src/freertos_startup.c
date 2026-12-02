#include "freertos_startup.h"
#include "freertos_console.h"
#include "freertos_storage.h"

#include "FreeRTOS.h"
#include "task.h"
#include "app.h"

#include <stdio.h>

#define APP_STACK_WORDS 2048U

static void app_task(void *argument)
{
    (void)argument;
    printf("RTOS READY kernel=%s tick_hz=%lu\r\n",
           tskKERNEL_VERSION_NUMBER, (unsigned long)configTICK_RATE_HZ);
    fflush(stdout);

    for (;;) {
        app_process(HAL_GetTick());
        vTaskDelay(pdMS_TO_TICKS(1U));
    }
}

void freertos_start(void)
{
    if (freertos_storage_start() && freertos_console_start() &&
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
