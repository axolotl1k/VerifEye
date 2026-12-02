#include "freertos_storage.h"

#include "FreeRTOS.h"
#include "semphr.h"
#include "storage_work.h"
#include "task.h"

#define STORAGE_STACK_WORDS 1024U

static TaskHandle_t storage_handle;
static SemaphoreHandle_t console_done;

static void wake_storage(void)
{
    xTaskNotifyGive(storage_handle);
}

static void wait_for_console(void)
{
    (void)xSemaphoreTake(console_done, portMAX_DELAY);
}

static void storage_task(void *argument)
{
    (void)argument;
    for (;;) {
        (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (storage_work_process()) { (void)xSemaphoreGive(console_done); }
    }
}

bool freertos_storage_start(void)
{
    console_done = xSemaphoreCreateBinary();
    if (console_done == NULL || xTaskCreate(storage_task, "LittleFS", STORAGE_STACK_WORDS, NULL,
                                           tskIDLE_PRIORITY + 1U, &storage_handle) != pdPASS)
    {
        return false;
    }
    storage_work_init(wake_storage, wait_for_console);
    return true;
}
