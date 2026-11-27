#include "unity.h"
#include "platform_camera.h"
#include "main.h"
#include <string.h>

DCMI_TypeDef test_dcmi;
DMA_Stream_TypeDef test_dma_stream;
DMA_TypeDef test_dma;
SCB_Type test_scb;
DWT_Type test_dwt;
CoreDebug_Type test_core_debug;
uint32_t SystemCoreClock = 216000000U;
DCMI_HandleTypeDef hdcmi;
DMA_HandleTypeDef hdma_dcmi;
I2C_HandleTypeDef hi2c1;
static uint32_t mask, tick, transferred_words, destination;
static unsigned saved_callback_calls, hal_dma_irq_calls, clean_calls, invalidate_calls;
static unsigned gpio_calls, pending_clears;
static bool dma_irq_enabled, dcmi_irq_enabled, late_events;
static HAL_StatusTypeDef start_result, stop_result;

uint32_t __get_PRIMASK(void) { return mask; }
void __set_PRIMASK(uint32_t value) { mask = value; }
void __disable_irq(void) { mask = 1U; }
void test_dcmi_reset(void) { memset(&test_dcmi, 0, sizeof(test_dcmi)); }
void HAL_NVIC_EnableIRQ(uint32_t irq)
{
    if (irq == DCMI_IRQn) dcmi_irq_enabled = true;
    else dma_irq_enabled = true;
}
void HAL_NVIC_DisableIRQ(uint32_t irq)
{
    if (irq == DCMI_IRQn) dcmi_irq_enabled = false;
    else dma_irq_enabled = false;
}
void HAL_NVIC_ClearPendingIRQ(uint32_t irq) { (void)irq; ++pending_clears; }
uint32_t HAL_GetTick(void) { return tick; }
void HAL_Delay(uint32_t ms) { tick += ms; }
void HAL_GPIO_WritePin(uint32_t port, uint32_t pin, uint32_t value)
{ (void)port; (void)pin; (void)value; ++gpio_calls; }
HAL_StatusTypeDef HAL_I2C_Mem_Write(I2C_HandleTypeDef *i, uint16_t a, uint16_t r,
                                    uint16_t s, uint8_t *v, uint16_t n, uint32_t t)
{ (void)i; (void)a; (void)r; (void)s; (void)v; (void)n; (void)t; return HAL_OK; }
HAL_StatusTypeDef HAL_I2C_Mem_Read(I2C_HandleTypeDef *i, uint16_t a, uint16_t r,
                                   uint16_t s, uint8_t *v, uint16_t n, uint32_t t)
{ (void)i; (void)a; (void)r; (void)s; (void)n; (void)t; *v = 0x56; return HAL_OK; }
HAL_StatusTypeDef HAL_DCMI_Init(DCMI_HandleTypeDef *h) { h->ErrorCode = 0; h->Instance->CR |= h->Init.HSPolarity; return HAL_OK; }
HAL_StatusTypeDef HAL_DMA_Init(DMA_HandleTypeDef *h)
{ h->ErrorCode = 0; h->State = HAL_DMA_STATE_READY; return HAL_OK; }
HAL_StatusTypeDef HAL_DCMI_Stop(DCMI_HandleTypeDef *h)
{
    TEST_ASSERT_FALSE(dcmi_irq_enabled);
    TEST_ASSERT_FALSE(dma_irq_enabled);
    if (stop_result != HAL_OK) return stop_result;
    h->Instance->CR = 0;
    test_dma_stream.CR = 0;
    if (late_events)
    {
        test_dcmi.RISR = test_dcmi.MISR = DCMI_IT_FRAME;
        test_dma.LISR = DMA_FLAG_TCIF1_5;
        platform_camera_dcmi_irq();
        platform_camera_dma_irq();
    }
    return HAL_OK;
}
static void saved_complete(DMA_HandleTypeDef *h)
{ (void)h; ++saved_callback_calls; test_dcmi.IER |= DCMI_IT_FRAME; }
HAL_StatusTypeDef HAL_DCMI_Start_DMA(DCMI_HandleTypeDef *h, uint32_t mode,
                                     uint32_t data, uint32_t words)
{
    TEST_ASSERT_EQUAL(DCMI_MODE_SNAPSHOT, mode);
    TEST_ASSERT_EQUAL_UINT32(1, mask);
    h->DMA_Handle->XferCpltCallback = saved_complete;
    transferred_words = words;
    destination = data;
    test_dma_stream.NDTR = words;
    test_dma_stream.CR = DMA_SxCR_EN | DMA_IT_TC | DMA_IT_TE | DMA_IT_DME;
    test_dma_stream.FCR = DMA_IT_FE;
    hdma_dcmi.State = HAL_DMA_STATE_BUSY;
    test_dcmi.CR = DCMI_MODE_SNAPSHOT | DCMI_CR_CAPTURE | DCMI_CR_ENABLE;
    return start_result;
}
void HAL_DMA_IRQHandler(DMA_HandleTypeDef *h)
{
    ++hal_dma_irq_calls;
    if ((test_dma.LISR & DMA_FLAG_TCIF1_5) != 0U)
    {
        test_dma.LISR &= ~DMA_FLAG_TCIF1_5;
        test_dma_stream.NDTR = 0;
        test_dma_stream.CR &= ~DMA_SxCR_EN;
        hdma_dcmi.State = HAL_DMA_STATE_READY;
        h->XferCpltCallback(h);
    }
}
void HAL_DCMI_IRQHandler(DCMI_HandleTypeDef *h)
{
    if ((test_dcmi.MISR & DCMI_IT_FRAME) != 0U)
    {
        __HAL_DCMI_CLEAR_FLAG(h, DCMI_IT_FRAME);
        test_dcmi.CR &= ~DCMI_CR_CAPTURE;
        HAL_DCMI_FrameEventCallback(h);
    }
    if ((test_dcmi.MISR & DCMI_IT_OVR) != 0U)
    {
        __HAL_DCMI_CLEAR_FLAG(h, DCMI_IT_OVR);
        h->ErrorCode |= HAL_DCMI_ERROR_OVR;
        HAL_DCMI_ErrorCallback(h);
    }
}
void SCB_CleanInvalidateDCache_by_Addr(uint32_t *a, int32_t n)
{ TEST_ASSERT_EQUAL_UINT32(0, (uintptr_t)a & 31U); TEST_ASSERT_EQUAL_INT32(153664, n); ++clean_calls; }
void SCB_InvalidateDCache_by_Addr(uint32_t *a, int32_t n)
{ TEST_ASSERT_EQUAL_UINT32(0, (uintptr_t)a & 31U); TEST_ASSERT_EQUAL_INT32(153664, n); ++invalidate_calls; }

void setUp(void)
{
    memset(&test_dcmi, 0, sizeof(test_dcmi));
    memset(&test_dma_stream, 0, sizeof(test_dma_stream));
    memset(&test_dma, 0, sizeof(test_dma));
    test_scb.CCR = 0;
    memset(&test_dwt, 0, sizeof(test_dwt));
    hdma_dcmi = (DMA_HandleTypeDef){.Instance = DMA2_Stream1,
        .Init = {.Mode = DMA_NORMAL, .PeriphDataAlignment = DMA_PDATAALIGN_WORD,
                 .MemDataAlignment = DMA_MDATAALIGN_WORD}};
    hdcmi = (DCMI_HandleTypeDef){.Instance = DCMI, .DMA_Handle = &hdma_dcmi,
        .Init = {.PCKPolarity = DCMI_PCKPOLARITY_RISING, .HSPolarity = DCMI_HSPOLARITY_HIGH,
                 .VSPolarity = DCMI_VSPOLARITY_HIGH, .ExtendedDataMode = DCMI_EXTEND_DATA_8B,
                 .JPEGMode = DCMI_JPEG_DISABLE}};
    mask = tick = saved_callback_calls = hal_dma_irq_calls = 0;
    clean_calls = invalidate_calls = gpio_calls = pending_clears = 0;
    dma_irq_enabled = dcmi_irq_enabled = late_events = false;
    start_result = stop_result = HAL_OK;
    TEST_ASSERT_EQUAL(VE_OK, platform_camera_capture_init());
}
void tearDown(void) { mask = 0; stop_result = HAL_OK; (void)platform_camera_capture_stop(NULL); }

static void start(uint32_t gen)
{ TEST_ASSERT_EQUAL(VE_OK, platform_camera_capture_start((uint8_t *)0x20000020U, 153600U, gen)); }

static void test_vsync_to_dma_uses_first_edge_and_handles_cycle_wrap(void)
{
    test_dwt.CYCCNT = UINT32_MAX - 215U;
    start(1);
    test_dwt.CYCCNT = 216U;
    test_dcmi.RISR = test_dcmi.MISR = DCMI_IT_VSYNC;
    platform_camera_dcmi_irq();
    TEST_ASSERT_BITS_LOW(DCMI_IT_VSYNC, test_dcmi.IER);
    test_dwt.CYCCNT += 216U;
    test_dcmi.RISR = test_dcmi.MISR = DCMI_IT_VSYNC;
    platform_camera_dcmi_irq();
    test_dwt.CYCCNT += 216U;
    test_dma.LISR = DMA_FLAG_TCIF1_5;
    platform_camera_dma_irq();
    platform_camera_report_t report;
    TEST_ASSERT_EQUAL(VE_OK, platform_camera_capture_stop(&report));
    TEST_ASSERT_TRUE(report.timing_valid);
    TEST_ASSERT_EQUAL_UINT32(2, report.wait_vsync_us);
    TEST_ASSERT_EQUAL_UINT32(2, report.vsync_dma_us);

    start(2);
    test_dma.LISR = DMA_FLAG_TCIF1_5;
    platform_camera_dma_irq();
    TEST_ASSERT_EQUAL(VE_OK, platform_camera_capture_stop(&report));
    TEST_ASSERT_FALSE(report.timing_valid);
}

static void test_word_count_callbacks_and_irq_mask_restore(void)
{
    mask = 1;
    start(1);
    TEST_ASSERT_EQUAL_UINT32(1, mask);
    TEST_ASSERT_EQUAL_UINT32(38400, transferred_words);
    TEST_ASSERT_EQUAL_HEX32(0x20000020, destination);
    TEST_ASSERT_TRUE(dcmi_irq_enabled && dma_irq_enabled);
    TEST_ASSERT_EQUAL(VE_BUSY, platform_camera_capture_start((uint8_t *)0x20000020, 153600, 2));
    tick = 20;
    test_dma.LISR = DMA_FLAG_TCIF1_5;
    platform_camera_dma_irq();
    TEST_ASSERT_EQUAL_UINT(1, saved_callback_calls);
    platform_camera_report_t report;
    platform_camera_capture_poll(&report);
    TEST_ASSERT_EQUAL_UINT32(PLATFORM_CAMERA_DMA_DONE, report.events);
    test_dcmi.RISR = test_dcmi.MISR = DCMI_IT_FRAME;
    tick = 21;
    platform_camera_dcmi_irq();
    platform_camera_capture_poll(&report);
    TEST_ASSERT_EQUAL_UINT32(3, report.events);
    TEST_ASSERT_EQUAL_UINT32(0, report.remaining_words);
    TEST_ASSERT_FALSE(report.capture_active || report.dma_active);
    TEST_ASSERT_EQUAL_UINT32(21, report.frame_end_ms);
    TEST_ASSERT_EQUAL_UINT32(20, report.dma_end_ms);
    TEST_ASSERT_EQUAL(VE_OK, platform_camera_capture_stop(&report));
}

static void test_errors_bypass_hal_dma_wait_and_are_latched(void)
{
    start(3);
    test_dma.LISR = DMA_FLAG_TEIF1_5 | DMA_FLAG_FEIF1_5 | DMA_FLAG_DMEIF1_5;
    platform_camera_dma_irq();
    TEST_ASSERT_EQUAL_UINT(0, hal_dma_irq_calls);
    platform_camera_report_t report;
    platform_camera_capture_poll(&report);
    TEST_ASSERT_EQUAL_UINT32(7, report.dma_error);
    TEST_ASSERT_BITS_HIGH(PLATFORM_CAMERA_ERROR, report.events);
    TEST_ASSERT_FALSE(report.dma_active);
    TEST_ASSERT_EQUAL(VE_OK, platform_camera_capture_stop(&report));
    start(4);
    test_dcmi.RISR = test_dcmi.MISR = DCMI_IT_OVR;
    platform_camera_dcmi_irq();
    platform_camera_capture_poll(&report);
    TEST_ASSERT_BITS_HIGH(HAL_DCMI_ERROR_OVR, report.dcmi_error);
}

static void test_frame_before_dma_and_duplicate_callbacks_preserve_first_timestamp(void)
{
    start(2);
    tick = 10;
    test_dcmi.RISR = test_dcmi.MISR = DCMI_IT_FRAME;
    platform_camera_dcmi_irq();
    tick = 11;
    HAL_DCMI_FrameEventCallback(&hdcmi); /* Duplicate does not change EOF time. */
    test_dma.LISR = DMA_FLAG_TCIF1_5;
    platform_camera_dma_irq();
    platform_camera_report_t report;
    platform_camera_capture_poll(&report);
    TEST_ASSERT_EQUAL_UINT32(3, report.events);
    TEST_ASSERT_EQUAL_UINT32(10, report.frame_end_ms);
    TEST_ASSERT_EQUAL_UINT32(11, report.dma_end_ms);
    TEST_ASSERT_BITS_LOW(DCMI_IT_FRAME, test_dcmi.IER);
    TEST_ASSERT_EQUAL(VE_OK, platform_camera_capture_stop(NULL));
    HAL_DCMI_FrameEventCallback(&hdcmi); /* Disarmed callback cannot add events. */
    HAL_DCMI_FrameEventCallback(NULL);
    HAL_DCMI_ErrorCallback(NULL);
}

static void test_stale_pending_flags_and_late_irqs_cannot_rearm_old_capture(void)
{
    start(5);
    late_events = true;
    TEST_ASSERT_EQUAL(VE_OK, platform_camera_capture_stop(NULL));
    test_dma.LISR = DMA_FLAG_TCIF1_5 | DMA_FLAG_TEIF1_5;
    test_dcmi.RISR = test_dcmi.MISR = DCMI_IT_FRAME | DCMI_IT_OVR;
    start(6); /* Purge both peripheral and NVIC pending flags before arm. */
    platform_camera_dma_irq();
    platform_camera_dcmi_irq();
    platform_camera_report_t report;
    platform_camera_capture_poll(&report);
    TEST_ASSERT_EQUAL_UINT32(6, report.generation);
    TEST_ASSERT_EQUAL_UINT32(0, report.events);
    TEST_ASSERT_EQUAL_UINT32(38400, report.remaining_words);
    TEST_ASSERT_EQUAL_UINT(0, saved_callback_calls);
    TEST_ASSERT_GREATER_THAN(0, pending_clears);
}

static void test_poll_checks_unserviced_errors_and_stop_failure_blocks_reuse(void)
{
    start(7);
    test_dcmi.RISR = DCMI_IT_ERR;
    test_dma.LISR = DMA_FLAG_TEIF1_5;
    platform_camera_report_t report;
    platform_camera_capture_poll(&report);
    TEST_ASSERT_BITS_HIGH(HAL_DCMI_ERROR_SYNC, report.dcmi_error);
    TEST_ASSERT_BITS_HIGH(HAL_DMA_ERROR_TE, report.dma_error);
    stop_result = HAL_TIMEOUT;
    TEST_ASSERT_EQUAL(VE_IO_ERROR, platform_camera_capture_stop(&report));
    TEST_ASSERT_EQUAL(VE_BUSY, platform_camera_capture_start((uint8_t *)0x20000020, 153600, 8));
    stop_result = HAL_OK;
    TEST_ASSERT_EQUAL(VE_OK, platform_camera_capture_init());
    start(8);
}

static void test_hsync_validation_and_reinitialization(void)
{
    hdcmi.Init.HSPolarity = DCMI_HSPOLARITY_LOW;
    TEST_ASSERT_EQUAL(VE_INVALID, platform_camera_capture_init());
    hdcmi.Init.HSPolarity = DCMI_HSPOLARITY_HIGH;
    TEST_ASSERT_EQUAL(VE_OK, platform_camera_capture_init());
    start(9);
    TEST_ASSERT_EQUAL(VE_OK, platform_camera_capture_stop(NULL));
    TEST_ASSERT_EQUAL(DCMI_HSPOLARITY_HIGH, hdcmi.Init.HSPolarity);
    TEST_ASSERT_BITS_HIGH(DCMI_HSPOLARITY_HIGH, hdcmi.Instance->CR);
    TEST_ASSERT_EQUAL(VE_OK, platform_camera_capture_init());
    TEST_ASSERT_BITS_HIGH(DCMI_HSPOLARITY_HIGH, hdcmi.Instance->CR);
}

static void test_invalid_buffers_and_cube_configuration(void)
{
    const uintptr_t addresses[] = {0, 0x20000021, 0x1fffffe0, 0x20080000, 0x2007ffe0};
    for (unsigned i = 0; i < sizeof(addresses) / sizeof(addresses[0]); ++i)
        TEST_ASSERT_EQUAL(VE_INVALID, platform_camera_capture_start((uint8_t *)addresses[i], 153600, 1));
    TEST_ASSERT_EQUAL(VE_INVALID, platform_camera_capture_start((uint8_t *)0x20000020, 0, 1));
    TEST_ASSERT_EQUAL(VE_INVALID, platform_camera_capture_start((uint8_t *)0x20000020, 3, 1));
    TEST_ASSERT_EQUAL(VE_INVALID, platform_camera_capture_start((uint8_t *)0x20000020, 262144, 1));
    TEST_ASSERT_EQUAL(VE_INVALID, platform_camera_capture_start((uint8_t *)0x20000020, 153600, 0));
    hdma_dcmi.Init.Mode = 1;
    TEST_ASSERT_EQUAL(VE_INVALID, platform_camera_capture_init());
    hdma_dcmi.Init.Mode = DMA_NORMAL;
    hdcmi.Init.PCKPolarity = 0;
    TEST_ASSERT_EQUAL(VE_INVALID, platform_camera_capture_init());
}

static void test_cache_ranges_power_idempotence_and_tick_extension(void)
{
    platform_camera_power_on();
    unsigned first = gpio_calls;
    platform_camera_power_on();
    TEST_ASSERT_EQUAL_UINT(first, gpio_calls);
    uint8_t value = 0;
    const ov5640_ops_t *ops = platform_camera_get_ops();
    TEST_ASSERT_TRUE(ops->write_reg(0x3008, 0x42));
    TEST_ASSERT_TRUE(ops->read_reg(0x300a, &value));
    TEST_ASSERT_FALSE(ops->read_reg(0x300a, NULL));
    ops->delay_ms(5);
    TEST_ASSERT_EQUAL_UINT32(tick, platform_camera_now_ms());
    platform_camera_buffer_prepare((void *)0x20000000, 153664);
    platform_camera_buffer_complete((void *)0x20000000, 153664);
    TEST_ASSERT_EQUAL_UINT(0, clean_calls + invalidate_calls);
    test_scb.CCR = SCB_CCR_DC_Msk;
    platform_camera_buffer_prepare((void *)0x20000000, 153664);
    platform_camera_buffer_complete((void *)0x20000000, 153664);
    TEST_ASSERT_EQUAL_UINT(1, clean_calls);
    TEST_ASSERT_EQUAL_UINT(1, invalidate_calls);
    tick = UINT32_MAX;
    uint64_t before = platform_camera_now_us();
    tick = 1;
    TEST_ASSERT_EQUAL_UINT64(2000, platform_camera_now_us() - before);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_vsync_to_dma_uses_first_edge_and_handles_cycle_wrap);
    RUN_TEST(test_word_count_callbacks_and_irq_mask_restore);
    RUN_TEST(test_errors_bypass_hal_dma_wait_and_are_latched);
    RUN_TEST(test_frame_before_dma_and_duplicate_callbacks_preserve_first_timestamp);
    RUN_TEST(test_stale_pending_flags_and_late_irqs_cannot_rearm_old_capture);
    RUN_TEST(test_poll_checks_unserviced_errors_and_stop_failure_blocks_reuse);
    RUN_TEST(test_hsync_validation_and_reinitialization);
    RUN_TEST(test_invalid_buffers_and_cube_configuration);
    RUN_TEST(test_cache_ranges_power_idempotence_and_tick_extension);
    return UNITY_END();
}
