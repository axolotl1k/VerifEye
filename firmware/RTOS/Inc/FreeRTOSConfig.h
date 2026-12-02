#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

#include "main.h"

#define configCPU_CLOCK_HZ                     (SystemCoreClock)
#define configTICK_RATE_HZ                      1000U
#define configTICK_TYPE_WIDTH_IN_BITS          TICK_TYPE_WIDTH_32_BITS
#define configUSE_PREEMPTION                   1
#define configMAX_PRIORITIES                   7U

#define configMINIMAL_STACK_SIZE               256U
#define configMAX_TASK_NAME_LEN                16U
#define configSUPPORT_DYNAMIC_ALLOCATION       1
#define configTOTAL_HEAP_SIZE                  (28U * 1024U)
#define configCHECK_FOR_STACK_OVERFLOW         2
#define configUSE_MALLOC_FAILED_HOOK           1

#define configUSE_IDLE_HOOK                    0
#define configUSE_TICK_HOOK                    0
#define INCLUDE_vTaskDelay                     1
#define INCLUDE_xTaskDelayUntil                1
#define INCLUDE_uxTaskGetStackHighWaterMark    1

#define configPRIO_BITS                        __NVIC_PRIO_BITS
#define configLIBRARY_LOWEST_INTERRUPT_PRIORITY        15U
/* Only ISRs at priorities 5..15 may use the FreeRTOS FromISR API. */
#define configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY    5U
#define configKERNEL_INTERRUPT_PRIORITY \
    (configLIBRARY_LOWEST_INTERRUPT_PRIORITY << (8U - configPRIO_BITS))
#define configMAX_SYSCALL_INTERRUPT_PRIORITY \
    (configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY << (8U - configPRIO_BITS))

#define configASSERT(condition)            \
    do {                                   \
        if (!(condition)) {                \
            Error_Handler();               \
        }                                  \
    } while (0)

#define vPortSVCHandler    SVC_Handler
#define xPortPendSVHandler PendSV_Handler
#define xPortSysTickHandler SysTick_Handler

#endif
