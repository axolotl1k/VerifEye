#include "unity.h"
#include "main.h"
#include "platform_buttons.h"
#include "platform_motor.h"
#include "platform_perf.h"
#include "button.h"

GPIO_TypeDef test_gpio;
static uint32_t tick, primask;
static unsigned reads;
static bool trigger_level, mode_level;
static GPIO_PinState motor_level;
static unsigned mode_wakeups;
static button_t trigger_button, mode_button;

uint32_t __get_PRIMASK(void) { return primask; }
void __disable_irq(void) { primask = 1U; }
void __set_PRIMASK(uint32_t value) { primask = value; }
uint32_t HAL_GetTick(void) { return tick; }
uint32_t platform_perf_cycles(void) { return tick * 1000U; }
GPIO_PinState HAL_GPIO_ReadPin(GPIO_TypeDef *port, uint16_t pin)
{
    TEST_ASSERT_EQUAL_PTR(&test_gpio, port);
    reads++;
    return (pin == BTN_TRIG_Pin ? trigger_level : mode_level)
               ? GPIO_PIN_RESET : GPIO_PIN_SET;
}

void HAL_GPIO_WritePin(GPIO_TypeDef *port, uint16_t pin, GPIO_PinState state)
{
    TEST_ASSERT_EQUAL_PTR(MOTOR_EN_GPIO_Port, port);
    TEST_ASSERT_EQUAL_UINT16(MOTOR_EN_Pin, pin);
    motor_level = state;
}

static void initialize(void)
{
    platform_button_event_t trigger, mode;
    platform_buttons_init(&trigger, &mode);
    button_init(&trigger_button, trigger.pressed, trigger.changed_at_ms, 30U);
    button_init(&mode_button, mode.pressed, mode.changed_at_ms, 30U);
}

void setUp(void)
{
    tick = 0U;
    primask = 0U;
    reads = 0U;
    trigger_level = false;
    mode_level = false;
    mode_wakeups = 0U;
    initialize();
}
void tearDown(void) { }

static void edge(bool mode, bool pressed, uint32_t time_ms)
{
    tick = time_ms;
    if (mode) mode_level = pressed;
    else trigger_level = pressed;
    HAL_GPIO_EXTI_Callback(mode ? BTN_MODE_Pin : BTN_TRIG_Pin);
}

static unsigned process(uint32_t now_ms)
{
    platform_button_event_t trigger, mode;
    const unsigned before = reads;
    platform_buttons_take_events(&trigger, &mode);
    TEST_ASSERT_EQUAL_UINT(before, reads);
    if (trigger.changed)
        button_on_edge(&trigger_button, trigger.pressed, trigger.changed_at_ms);
    if (mode.changed)
        button_on_edge(&mode_button, mode.pressed, mode.changed_at_ms);
    const unsigned result = button_process(&trigger_button, now_ms) ? 1U : 0U;
    return result | (button_process(&mode_button, now_ms) ? 2U : 0U);
}

static void test_levels_without_irq_do_not_generate_events(void)
{
    trigger_level = true;
    mode_level = true;
    TEST_ASSERT_EQUAL_UINT(0U, process(100U));
    TEST_ASSERT_EQUAL_UINT(2U, reads);
    HAL_GPIO_EXTI_Callback(1U);
    TEST_ASSERT_EQUAL_UINT(2U, reads);
}

static void test_irq_press_hold_release_and_repeat(void)
{
    edge(false, true, 10U);
    TEST_ASSERT_EQUAL_UINT(0U, process(39U));
    TEST_ASSERT_EQUAL_UINT(1U, process(40U));
    TEST_ASSERT_EQUAL_UINT(0U, process(500U));
    edge(false, false, 510U);
    TEST_ASSERT_EQUAL_UINT(0U, process(540U));
    edge(false, true, 550U);
    TEST_ASSERT_EQUAL_UINT(1U, process(580U));
    TEST_ASSERT_EQUAL_UINT(0U, process(600U));
}

static void test_coalesced_bounce_restarts_debounce(void)
{
    edge(false, true, 10U);
    TEST_ASSERT_EQUAL_UINT(0U, process(10U));
    edge(false, false, 35U);
    edge(false, true, 36U);
    TEST_ASSERT_EQUAL_UINT(0U, process(40U));
    TEST_ASSERT_EQUAL_UINT(0U, process(65U));
    TEST_ASSERT_EQUAL_UINT(1U, process(66U));
    edge(true, true, 100U);
    edge(true, false, 110U);
    TEST_ASSERT_EQUAL_UINT(0U, process(150U));
}

static void test_simultaneous_buttons_and_initially_held(void)
{
    trigger_level = true;
    initialize();
    TEST_ASSERT_EQUAL_UINT(0U, process(100U));
    edge(false, false, 110U);
    TEST_ASSERT_EQUAL_UINT(0U, process(140U));
    edge(false, true, 150U);
    edge(true, true, 150U);
    TEST_ASSERT_EQUAL_UINT(3U, process(180U));
}

static void test_newer_irq_timestamp_and_clock_wraparound(void)
{
    edge(false, true, 101U);
    TEST_ASSERT_EQUAL_UINT(0U, process(100U));
    TEST_ASSERT_EQUAL_UINT(0U, process(130U));
    TEST_ASSERT_EQUAL_UINT(1U, process(131U));
    edge(true, true, UINT32_MAX - 10U);
    TEST_ASSERT_EQUAL_UINT(0U, process(18U));
    TEST_ASSERT_EQUAL_UINT(2U, process(19U));
}

static void test_mailbox_consumption_preserves_irq_mask(void)
{
    platform_button_event_t trigger, mode;
    primask = 1U;
    initialize();
    TEST_ASSERT_EQUAL_UINT(1U, primask);
    edge(false, true, 10U);
    platform_buttons_take_events(&trigger, &mode);
    TEST_ASSERT_TRUE(trigger.changed);
    TEST_ASSERT_EQUAL_UINT(10U, trigger.changed_at_ms);
    TEST_ASSERT_EQUAL_UINT(1U, primask);
    platform_buttons_take_events(&trigger, &mode);
    TEST_ASSERT_FALSE(trigger.changed);
    primask = 0U;
    edge(true, true, 11U);
    platform_buttons_take_events(&trigger, &mode);
    TEST_ASSERT_TRUE(mode.changed);
    TEST_ASSERT_EQUAL_UINT(0U, primask);
}

static void test_mode_press_is_retained_until_read(void)
{
    platform_button_event_t trigger, mode;
    edge(true, true, 10U);
    edge(true, false, 39U);
    platform_buttons_take_events(&trigger, &mode);
    TEST_ASSERT_FALSE(mode.completed_press);

    edge(true, true, 100U);
    edge(true, false, 131U);
    platform_buttons_take_events(&trigger, &mode);
    TEST_ASSERT_TRUE(mode.completed_press);
    TEST_ASSERT_EQUAL_UINT32(100U, mode.completed_press_at_ms);
    TEST_ASSERT_EQUAL_UINT32(100000U, mode.completed_press_at_cycles);
    TEST_ASSERT_FALSE(mode.pressed);
    platform_buttons_take_events(&trigger, &mode);
    TEST_ASSERT_FALSE(mode.completed_press);
}

static void wake_mode_task(void) { ++mode_wakeups; }

static void test_mode_notifies_without_consuming_the_edge(void)
{
    platform_buttons_set_mode_wakeup(wake_mode_task);
    edge(false, true, 10U);
    TEST_ASSERT_EQUAL_UINT(0U, mode_wakeups);
    edge(true, true, 15U);
    TEST_ASSERT_EQUAL_UINT(1U, mode_wakeups);
    const platform_button_event_t peeked = platform_buttons_peek_mode();
    TEST_ASSERT_TRUE(peeked.pressed);
    TEST_ASSERT_EQUAL_UINT32(15U, peeked.changed_at_ms);
    TEST_ASSERT_EQUAL_UINT(3U, process(45U));
}

static void test_stop_keeps_motor_off_until_consumed_and_acknowledged(void)
{
    platform_motor_set_enabled(true);
    TEST_ASSERT_EQUAL(GPIO_PIN_SET, motor_level);
    tick = 40U;
    platform_motor_latch_stop(10U, 10000U);
    TEST_ASSERT_EQUAL(GPIO_PIN_RESET, motor_level);

    tick = 50U;
    platform_motor_latch_stop(20U, 20000U);
    platform_motor_acknowledge_stop();
    platform_motor_set_enabled(true);
    TEST_ASSERT_EQUAL(GPIO_PIN_RESET, motor_level);

    platform_motor_stop_t stop;
    TEST_ASSERT_TRUE(platform_motor_take_stop(&stop));
    TEST_ASSERT_EQUAL_UINT32(10U, stop.edge_ms);
    TEST_ASSERT_EQUAL_UINT32(40000U, stop.stopped_cycles);
    TEST_ASSERT_FALSE(platform_motor_take_stop(&stop));
    platform_motor_set_enabled(true);
    TEST_ASSERT_EQUAL(GPIO_PIN_RESET, motor_level);
    platform_motor_acknowledge_stop();
    TEST_ASSERT_EQUAL(GPIO_PIN_RESET, motor_level);
    platform_motor_set_enabled(true);
    TEST_ASSERT_EQUAL(GPIO_PIN_SET, motor_level);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_levels_without_irq_do_not_generate_events);
    RUN_TEST(test_irq_press_hold_release_and_repeat);
    RUN_TEST(test_coalesced_bounce_restarts_debounce);
    RUN_TEST(test_simultaneous_buttons_and_initially_held);
    RUN_TEST(test_newer_irq_timestamp_and_clock_wraparound);
    RUN_TEST(test_mailbox_consumption_preserves_irq_mask);
    RUN_TEST(test_mode_press_is_retained_until_read);
    RUN_TEST(test_mode_notifies_without_consuming_the_edge);
    RUN_TEST(test_stop_keeps_motor_off_until_consumed_and_acknowledged);
    return UNITY_END();
}
