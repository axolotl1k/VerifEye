#include "qp_board.h"

#include "qpc.h"
#include "qsafe.h"
#include "platform_perf.h"
#include "qp_diagnostics.h"
#include "qp_control_signals.h"
#include "qp_io.h"

#ifdef VERIFEYE_QPC_IO_TEST
void qp_io_test_start(void);
#endif

_Static_assert(QP_VERSION == 816U, "VerifEye Lab 5 requires QP/C 8.1.6");
_Static_assert(configMAX_PRIORITIES > QF_MAX_ACTIVE, "FreeRTOS needs a slot for IDLE");

static QSubscrList subscribers[QP_MAX_PUB_SIG];

#if !defined(VERIFEYE_QPC_LIVE_CONTROL) && !defined(VERIFEYE_QPC_IO_TEST)
enum { BRINGUP_START_SIG = QP_CONTROL_SIG_END, BRINGUP_TICK_SIG, BRINGUP_MODE_EDGE_SIG };
enum { BRINGUP_PRIORITY = 1U, BRINGUP_QUEUE_LENGTH = 8U, BRINGUP_STACK_WORDS = 512U };

typedef struct {
    QActive super;
    QTimeEvt startup_tick;
} bringup_t;

static bringup_t bringup;
static QEvtPtr bringup_queue[BRINGUP_QUEUE_LENGTH];
static StackType_t bringup_stack[BRINGUP_STACK_WORDS];
static const QEvt mode_edge = QEVT_INITIALIZER(BRINGUP_MODE_EDGE_SIG);
#endif

static bool uart3_wait(uint32_t flag)
{
    const uint32_t started = platform_perf_cycles();
    const uint32_t limit = SystemCoreClock / 500U;
    while ((USART3->ISR & flag) == 0U) {
        if (platform_perf_cycles() - started >= limit) {
            return false;
        }
    }
    return true;
}

static void uart3_write(const char *text)
{
    while (*text != '\0' && uart3_wait(USART_ISR_TXE)) {
        USART3->TDR = (uint8_t)*text++;
    }
}

#if !defined(VERIFEYE_QPC_LIVE_CONTROL) && !defined(VERIFEYE_QPC_IO_TEST)
static QState bringup_ready(bringup_t * const me, const QEvt * const event)
{
    switch (event->sig) {
    case BRINGUP_MODE_EDGE_SIG:
        uart3_write("QP BRINGUP MODE_EDGE\r\n");
        return Q_HANDLED();
    default:
        return Q_SUPER(&QHsm_top);
    }
}

static QState bringup_waiting(bringup_t * const me, const QEvt * const event)
{
    switch (event->sig) {
    case BRINGUP_START_SIG:
        QTimeEvt_armX(&me->startup_tick, 1U, 0U);
        return Q_HANDLED();
    case BRINGUP_TICK_SIG:
        uart3_write("QP BRINGUP TIMER OK\r\n");
        __HAL_GPIO_EXTI_CLEAR_IT(BTN_TRIG_Pin | BTN_MODE_Pin);
        HAL_NVIC_ClearPendingIRQ(BTN_MODE_EXTI_IRQn);
        HAL_NVIC_EnableIRQ(BTN_MODE_EXTI_IRQn);
        return Q_TRAN(&bringup_ready);
    default:
        return Q_SUPER(&QHsm_top);
    }
}

static QState bringup_initial(bringup_t * const me, const QEvt * const event)
{
    (void)event;
    return Q_TRAN(&bringup_waiting);
}
#endif

uint32_t qp_board_ticks(uint32_t milliseconds)
{
    const uint32_t ticks = (uint32_t)(((uint64_t)milliseconds * configTICK_RATE_HZ + 999U) / 1000U);
    return ticks == 0U ? 1U : ticks;
}

void qp_board_start_ao(QActive *ao, const char *name, uint8_t priority, QEvtPtr *queue,
                       uint_fast16_t capacity, StackType_t *stack, uint_fast16_t stack_bytes)
{
    QActive_setAttr(ao, TASK_NAME_ATTR, name);
    QActive_start(ao, QF_prioSpec(priority, 0U), queue, capacity, stack, stack_bytes, NULL);
    qp_diag_register(ao, name, (uint16_t)capacity);
}

void qp_board_start(void)
{
#ifdef VERIFEYE_QPC_LIVE_CONTROL
    qp_camera_prepare();
#endif
    QF_init();
    QActive_psInit(subscribers, Q_DIM(subscribers));
    qp_diag_init_pool();
#if defined(VERIFEYE_QPC_INTEGRATED)
    qp_io_start(qp_controller_ao);
    qp_controller_start(qp_console_ao, qp_storage_ao);
#elif defined(VERIFEYE_QPC_CONTROL_TEST)
    qp_test_peers_start();
    qp_controller_start(qp_test_console_ao, qp_test_storage_ao);
#endif
#ifdef VERIFEYE_QPC_LIVE_CONTROL
    qp_safety_start(qp_controller_ao);
    qp_camera_start(qp_controller_ao);
#elif defined(VERIFEYE_QPC_IO_TEST)
    qp_io_test_start();
#else
    QActive_ctor(&bringup.super, Q_STATE_CAST(&bringup_initial));
    QTimeEvt_ctorX(&bringup.startup_tick, &bringup.super, BRINGUP_TICK_SIG, 0U);
    qp_board_start_ao(&bringup.super, "QPBringup", BRINGUP_PRIORITY, bringup_queue,
                      Q_DIM(bringup_queue), bringup_stack, sizeof(bringup_stack));
    QACTIVE_POST(&bringup.super, Q_NEW(QEvt, BRINGUP_START_SIG), NULL);
#endif
#ifndef VERIFEYE_QPC_IO_TEST
    qp_adc_start();
#endif
    (void)QF_run();
    Q_onError("qp_board", 1);
}

void qp_board_control_fault(void)
{
    Q_onError("controller_hw", 1);
}

void QF_onStartup(void)
{
    HAL_NVIC_SetPriority(BTN_MODE_EXTI_IRQn, configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY, 0U);
#if defined(VERIFEYE_QPC_INTEGRATED)
    uart3_write("QP INTEGRATED " QP_VERSION_STR " FreeRTOS " tskKERNEL_VERSION_NUMBER "\r\n");
#elif defined(VERIFEYE_QPC_IO_TEST)
    uart3_write("QP IO TEST (CLI and LittleFS; no inspection)\r\n");
#elif defined(VERIFEYE_QPC_CONTROL_TEST)
    uart3_write("QP CONTROL TEST " QP_VERSION_STR " FreeRTOS " tskKERNEL_VERSION_NUMBER "\r\n");
#else
    uart3_write("QP BRINGUP " QP_VERSION_STR " FreeRTOS " tskKERNEL_VERSION_NUMBER "\r\n");
#endif
}

void QF_onCleanup(void)
{
    HAL_NVIC_DisableIRQ(BTN_MODE_EXTI_IRQn);
    MOTOR_EN_GPIO_Port->BSRR = (uint32_t)MOTOR_EN_Pin << 16U;
}

void qp_board_button_irq(void)
{
#if defined(VERIFEYE_QPC_IO_TEST)
    __HAL_GPIO_EXTI_CLEAR_IT(BTN_MODE_Pin | BTN_TRIG_Pin);
#elif defined(VERIFEYE_QPC_LIVE_CONTROL)
    qp_safety_button_irq();
#else
    BaseType_t woken = pdFALSE;
    if (__HAL_GPIO_EXTI_GET_IT(BTN_MODE_Pin) != 0U) {
        __HAL_GPIO_EXTI_CLEAR_IT(BTN_MODE_Pin);
        if (!QACTIVE_POST_X_FROM_ISR(&bringup.super, &mode_edge, 0U, &woken, NULL)) {
            qp_diag_count_drop(&bringup.super);
        }
    }
    __HAL_GPIO_EXTI_CLEAR_IT(BTN_TRIG_Pin);
    portYIELD_FROM_ISR(woken);
#endif
}

void vApplicationTickHook(void)
{
    BaseType_t woken = pdFALSE;
    QTIMEEVT_TICK_FROM_ISR(0U, &woken, NULL);
    portYIELD_FROM_ISR(woken);
}

void vApplicationStackOverflowHook(TaskHandle_t task, char *task_name)
{
    (void)task;
    (void)task_name;
    Q_onError("stack", 1);
}

Q_NORETURN Q_onError(const char * const module, int_t const id)
{
    static const char hex[] = "0123456789abcdef";
    char code[9];
    const uint32_t value = (uint32_t)id;
    __disable_irq();
    MOTOR_EN_GPIO_Port->BSRR = (uint32_t)MOTOR_EN_Pin << 16U;
    for (unsigned i = 0U; i < 8U; ++i) {
        code[i] = hex[(value >> ((7U - i) * 4U)) & 0xFU];
    }
    code[8] = '\0';
    uart3_write("QP FAULT ");
    uart3_write(module);
    uart3_write(" 0x");
    uart3_write(code);
    uart3_write("\r\n");
    (void)uart3_wait(USART_ISR_TC);
    NVIC_SystemReset();
}
