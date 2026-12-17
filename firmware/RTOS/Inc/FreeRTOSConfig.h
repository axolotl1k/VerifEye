#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

#include "main.h"
#include "freertos_stats.h"

#define configCPU_CLOCK_HZ                     (SystemCoreClock)
#define configTICK_RATE_HZ                      1000U
#define configTICK_TYPE_WIDTH_IN_BITS          TICK_TYPE_WIDTH_32_BITS
#define configUSE_PREEMPTION                   1
#define configMAX_PRIORITIES                   7U

#define configMINIMAL_STACK_SIZE               256U
#define configMAX_TASK_NAME_LEN                16U
#ifdef VERIFEYE_QPC_BRINGUP
#define configSUPPORT_STATIC_ALLOCATION        1
#define configKERNEL_PROVIDED_STATIC_MEMORY    1
#define configSUPPORT_DYNAMIC_ALLOCATION       0
#define configUSE_MALLOC_FAILED_HOOK           0
#define configUSE_TICK_HOOK                    1
void qp_diag_queue_sent(const void *queue, unsigned long waiting_before);
#define traceQUEUE_SEND(queue) qp_diag_queue_sent((queue), (queue)->uxMessagesWaiting)
#define traceQUEUE_SEND_FROM_ISR(queue) traceQUEUE_SEND(queue)
#else
#define configSUPPORT_DYNAMIC_ALLOCATION       1
#define configTOTAL_HEAP_SIZE                  (28U * 1024U)
#define configUSE_MALLOC_FAILED_HOOK           1
#define configUSE_TICK_HOOK                    0
#endif
#define configCHECK_FOR_STACK_OVERFLOW         2
#define configUSE_TRACE_FACILITY               1
#define configRECORD_STACK_HIGH_ADDRESS        1
#define configGENERATE_RUN_TIME_STATS          1
#define configRUN_TIME_COUNTER_TYPE           uint64_t
#define portCONFIGURE_TIMER_FOR_RUN_TIME_STATS() freertos_runtime_start()
#define portGET_RUN_TIME_COUNTER_VALUE()      freertos_runtime_cycles()
#define traceTASK_SWITCHED_IN()                freertos_trace_switch_in(pxCurrentTCB->uxTCBNumber)

#define configUSE_IDLE_HOOK                    0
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

#endif
