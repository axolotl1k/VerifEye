#include "platform_camera.h"

#include "main.h"
#include "i2c.h"
#include "dcmi.h"
#include <stddef.h>

#define OV5640_I2C_ADDR_HAL (OV5640_SCCB_ADDR_7BIT << 1)

static bool powered;

void platform_camera_power_on(void)
{
    /* Shared with app_init: never reset an active camera twice in one boot. */
    if (powered) return;
    HAL_GPIO_WritePin(CAM_PWDN_GPIO_Port,
                      CAM_PWDN_Pin,
                      GPIO_PIN_RESET);
    HAL_Delay(10U);

    HAL_GPIO_WritePin(CAM_RESET_GPIO_Port,
                      CAM_RESET_Pin,
                      GPIO_PIN_RESET);
    HAL_Delay(20U);

    HAL_GPIO_WritePin(CAM_RESET_GPIO_Port,
                      CAM_RESET_Pin,
                      GPIO_PIN_SET);
    HAL_Delay(30U);
    powered = true;
}

static bool platform_i2c_write(uint16_t reg, uint8_t value)
{
    return HAL_I2C_Mem_Write(
        &hi2c1,
        OV5640_I2C_ADDR_HAL,
        reg,
        I2C_MEMADD_SIZE_16BIT,
        &value,
        1U,
        100U
    ) == HAL_OK;
}

static bool platform_i2c_read(uint16_t reg, uint8_t *value)
{
    if (value == NULL)
    {
        return false;
    }

    return HAL_I2C_Mem_Read(
        &hi2c1,
        OV5640_I2C_ADDR_HAL,
        reg,
        I2C_MEMADD_SIZE_16BIT,
        value,
        1U,
        100U
    ) == HAL_OK;
}

static void platform_delay(uint32_t ms)
{
    HAL_Delay(ms);
}

static const ov5640_ops_t camera_ops = {
    .write_reg = platform_i2c_write,
    .read_reg = platform_i2c_read,
    .delay_ms = platform_delay
};

const ov5640_ops_t *platform_camera_get_ops(void)
{
    return &camera_ops;
}

extern DMA_HandleTypeDef hdma_dcmi;

#define DCMI_ALL_INTERRUPTS (DCMI_IT_FRAME | DCMI_IT_OVR | DCMI_IT_ERR | \
                             DCMI_IT_VSYNC | DCMI_IT_LINE)
#define DMA_STREAM1_FLAGS (DMA_FLAG_FEIF1_5 | DMA_FLAG_DMEIF1_5 | \
                           DMA_FLAG_TEIF1_5 | DMA_FLAG_HTIF1_5 | DMA_FLAG_TCIF1_5)

static volatile platform_camera_report_t irq_report;
static volatile bool irq_armed;
static bool quiescent;
static void (*hal_dma_complete)(DMA_HandleTypeDef *);
static uint32_t arm_cycles;
static volatile uint32_t vsync_cycles, dma_cycles;
static volatile bool vsync_seen;

static void report_capture_timing(platform_camera_report_t *report)
{
    if (!vsync_seen || (report->events & PLATFORM_CAMERA_DMA_DONE) == 0U ||
        (DWT->CTRL & DWT_CTRL_CYCCNTENA_Msk) == 0U || SystemCoreClock == 0U)
        return;

    const uint32_t wait_cycles = vsync_cycles - arm_cycles;
    const uint32_t transfer_cycles = dma_cycles - vsync_cycles;
    report->wait_vsync_us = (uint32_t)((uint64_t)wait_cycles * 1000000U / SystemCoreClock);
    report->vsync_dma_us = (uint32_t)((uint64_t)transfer_cycles * 1000000U / SystemCoreClock);
    report->timing_valid = true;
}

static uint32_t lock_events(void)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    __DMB();
    return mask;
}

static void unlock_events(uint32_t mask)
{
    __DMB();
    __set_PRIMASK(mask);
}

static void clear_pending(void)
{
    __HAL_DCMI_CLEAR_FLAG(&hdcmi, DCMI_ALL_INTERRUPTS);
    __HAL_DMA_CLEAR_FLAG(&hdma_dcmi, DMA_STREAM1_FLAGS);
    HAL_NVIC_ClearPendingIRQ(DCMI_IRQn);
    HAL_NVIC_ClearPendingIRQ(DMA2_Stream1_IRQn);
    __DSB();
}

static uint32_t dma_errors(void)
{
    uint32_t raw = DMA2->LISR;
    uint32_t error = 0U;
    if ((raw & DMA_FLAG_TEIF1_5) != 0U) error |= HAL_DMA_ERROR_TE;
    if ((raw & DMA_FLAG_FEIF1_5) != 0U) error |= HAL_DMA_ERROR_FE;
    if ((raw & DMA_FLAG_DMEIF1_5) != 0U) error |= HAL_DMA_ERROR_DME;
    return error;
}

static void sample_report(platform_camera_report_t *out)
{
    *out = irq_report;
    out->remaining_words = __HAL_DMA_GET_COUNTER(&hdma_dcmi);
    out->capture_active = (hdcmi.Instance->CR & DCMI_CR_CAPTURE) != 0U;
    out->dma_active = (hdma_dcmi.Instance->CR & DMA_SxCR_EN) != 0U;
    out->dcmi_error |= hdcmi.ErrorCode;
    out->dma_error |= hdma_dcmi.ErrorCode | dma_errors();
    uint32_t raw = hdcmi.Instance->RISR;
    if ((raw & DCMI_FLAG_OVRRI) != 0U) out->dcmi_error |= HAL_DCMI_ERROR_OVR;
    if ((raw & DCMI_FLAG_ERRRI) != 0U) out->dcmi_error |= HAL_DCMI_ERROR_SYNC;
    if (out->dcmi_error != 0U || out->dma_error != 0U)
        out->events |= PLATFORM_CAMERA_ERROR;
}

ve_result_t platform_camera_capture_stop(platform_camera_report_t *final_report)
{
    /* Disarm before abort; purge late flags before rearming. HAL stop needs IRQs. */
    uint32_t mask = lock_events();
    irq_armed = false;
    HAL_NVIC_DisableIRQ(DCMI_IRQn);
    HAL_NVIC_DisableIRQ(DMA2_Stream1_IRQn);
    __HAL_DCMI_DISABLE_IT(&hdcmi, DCMI_ALL_INTERRUPTS);
    if (final_report != NULL) sample_report(final_report);
    unlock_events(mask);
    if (final_report != NULL) report_capture_timing(final_report);

    quiescent = false;
    /* HAL's abort accepts BUSY only; its DCMI error path may leave ABORT.
     * Foreground stop has exclusive ownership while both NVIC routes are off. */
    if ((hdma_dcmi.Instance->CR & DMA_SxCR_EN) != 0U)
        hdma_dcmi.State = HAL_DMA_STATE_BUSY;
    HAL_StatusTypeDef stopped = HAL_DCMI_Stop(&hdcmi);
    if (stopped != HAL_OK || (hdma_dcmi.Instance->CR & DMA_SxCR_EN) != 0U)
        return VE_IO_ERROR; /* No rearm unless DMA is proven stopped. */

    /* Flush the DCMI FIFO without resetting the sensor or other DMA users. */
    __HAL_RCC_DCMI_FORCE_RESET();
    __HAL_RCC_DCMI_RELEASE_RESET();
    hdcmi.ErrorCode = HAL_DCMI_ERROR_NONE;
    if (HAL_DCMI_Init(&hdcmi) != HAL_OK || HAL_DMA_Init(&hdma_dcmi) != HAL_OK)
        return VE_IO_ERROR;
    __HAL_DCMI_DISABLE_IT(&hdcmi, DCMI_ALL_INTERRUPTS);
    mask = lock_events();
    clear_pending();
    hal_dma_complete = NULL;
    quiescent = true;
    unlock_events(mask);
    return VE_OK;
}

ve_result_t platform_camera_capture_init(void)
{
    if (hdcmi.Instance != DCMI || hdcmi.DMA_Handle != &hdma_dcmi ||
        hdma_dcmi.Instance != DMA2_Stream1 ||
        hdma_dcmi.Init.Mode != DMA_NORMAL ||
        hdma_dcmi.Init.PeriphDataAlignment != DMA_PDATAALIGN_WORD ||
        hdma_dcmi.Init.MemDataAlignment != DMA_MDATAALIGN_WORD ||
        hdcmi.Init.PCKPolarity != DCMI_PCKPOLARITY_RISING ||
        hdcmi.Init.HSPolarity != DCMI_HSPOLARITY_HIGH ||
        hdcmi.Init.VSPolarity != DCMI_VSPOLARITY_HIGH ||
        hdcmi.Init.ExtendedDataMode != DCMI_EXTEND_DATA_8B ||
        hdcmi.Init.JPEGMode != DCMI_JPEG_DISABLE) return VE_INVALID;
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->LAR = 0xC5ACCE55U;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    __DSB();
    __ISB();
    return platform_camera_capture_stop(NULL);
}

static void dma_complete(DMA_HandleTypeDef *dma)
{
    if (irq_armed && (irq_report.events & PLATFORM_CAMERA_DMA_DONE) == 0U)
        dma_cycles = DWT->CYCCNT;
    /* Preserve bundled HAL bookkeeping (including enabling FRAME). */
    if (hal_dma_complete != NULL) hal_dma_complete(dma);
    if (irq_armed)
    {
        irq_report.dma_end_ms = HAL_GetTick();
        irq_report.events |= PLATFORM_CAMERA_DMA_DONE;
        /* FRAME may already have arrived while the last FIFO word drained. */
        if ((irq_report.events & PLATFORM_CAMERA_FRAME_END) != 0U)
            __HAL_DCMI_DISABLE_IT(&hdcmi, DCMI_IT_FRAME);
    }
}

ve_result_t platform_camera_capture_start(uint8_t *data, uint32_t size_bytes,
                                          uint32_t generation)
{
    uintptr_t begin = (uintptr_t)data;
    /* F767 DMA2 reaches DTCM via AHBS (AN4667); SRAM ends at 0x20080000. */
    if (data == NULL || (begin & 31U) != 0U || size_bytes == 0U ||
        (size_bytes & 3U) != 0U || size_bytes / 4U > 0xFFFFU ||
        begin < 0x20000000UL || begin >= 0x20080000UL ||
        size_bytes > 0x20080000UL - begin || generation == 0U) return VE_INVALID;
    if (!quiescent || irq_armed) return VE_BUSY;
    uint32_t mask = lock_events();
    clear_pending();
    irq_report = (platform_camera_report_t){ .generation = generation };
    vsync_seen = false;
    hdcmi.ErrorCode = HAL_DCMI_ERROR_NONE;
    hdma_dcmi.ErrorCode = HAL_DMA_ERROR_NONE;
    irq_armed = true;
    quiescent = false;
    /* HAL_DCMI_Start_DMA forwards Length unchanged to HAL_DMA_Start_IT.
     * With PSIZE=MSIZE=word: 153600 bytes / sizeof(uint32_t) = 38400 units. */
    arm_cycles = DWT->CYCCNT;
    HAL_StatusTypeDef started = HAL_DCMI_Start_DMA(&hdcmi, DCMI_MODE_SNAPSHOT,
                                                 (uint32_t)begin, size_bytes / 4U);
    hal_dma_complete = hdma_dcmi.XferCpltCallback;
    hdma_dcmi.XferCpltCallback = dma_complete;
    __HAL_DMA_DISABLE_IT(&hdma_dcmi, DMA_IT_HT);
    /* Observe incomplete frames even if DMA never reaches its target count. */
    __HAL_DCMI_ENABLE_IT(&hdcmi, DCMI_IT_FRAME | DCMI_IT_ERR | DCMI_IT_OVR | DCMI_IT_VSYNC);
    HAL_NVIC_EnableIRQ(DCMI_IRQn);
    HAL_NVIC_EnableIRQ(DMA2_Stream1_IRQn);
    unlock_events(mask);
    return started == HAL_OK ? VE_OK : VE_IO_ERROR;
}

void platform_camera_capture_poll(platform_camera_report_t *report)
{
    uint32_t mask = lock_events();
    sample_report(report);
    unlock_events(mask);
}

void HAL_DCMI_FrameEventCallback(DCMI_HandleTypeDef *camera)
{
    if (camera == &hdcmi && irq_armed &&
        (irq_report.events & PLATFORM_CAMERA_FRAME_END) == 0U)
    {
        irq_report.frame_end_ms = HAL_GetTick();
        irq_report.events |= PLATFORM_CAMERA_FRAME_END;
    }
}

void HAL_DCMI_ErrorCallback(DCMI_HandleTypeDef *camera)
{
    if (camera == &hdcmi && irq_armed)
    {
        irq_report.dcmi_error |= camera->ErrorCode;
        irq_report.dma_error |= camera->DMA_Handle->ErrorCode;
        irq_report.events |= PLATFORM_CAMERA_ERROR;
    }
}

void platform_camera_dcmi_irq(void)
{
    if (!irq_armed) {
        __HAL_DCMI_CLEAR_FLAG(&hdcmi, DCMI_ALL_INTERRUPTS);
        return;
    }
    if ((hdcmi.Instance->MISR & DCMI_IT_VSYNC) != 0U) {
        if (!vsync_seen && (irq_report.events & (PLATFORM_CAMERA_DMA_DONE | PLATFORM_CAMERA_FRAME_END)) == 0U) {
            vsync_cycles = DWT->CYCCNT;
            vsync_seen = true;
        }
        __HAL_DCMI_DISABLE_IT(&hdcmi, DCMI_IT_VSYNC);
        __HAL_DCMI_CLEAR_FLAG(&hdcmi, DCMI_IT_VSYNC);
    }
    HAL_DCMI_IRQHandler(&hdcmi);
}

void platform_camera_dma_irq(void)
{
    if (!irq_armed)
    {
        __HAL_DMA_CLEAR_FLAG(&hdma_dcmi, DMA_STREAM1_FLAGS);
        return;
    }
    /* HAL v1.3.3 spins on EN after TE; latch faults here and stop in foreground. */
    uint32_t error = dma_errors();
    if (error != 0U)
    {
        hdma_dcmi.ErrorCode |= error;
        irq_report.dma_error |= error;
        irq_report.events |= PLATFORM_CAMERA_ERROR;
        __HAL_DCMI_DISABLE_IT(&hdcmi, DCMI_ALL_INTERRUPTS);
        __HAL_DMA_DISABLE_IT(&hdma_dcmi, DMA_IT_TC | DMA_IT_HT | DMA_IT_TE | DMA_IT_DME);
        __HAL_DMA_DISABLE_IT(&hdma_dcmi, DMA_IT_FE);
        __HAL_DCMI_DISABLE(&hdcmi);
        __HAL_DMA_DISABLE(&hdma_dcmi);
        __HAL_DMA_CLEAR_FLAG(&hdma_dcmi, DMA_STREAM1_FLAGS);
        return;
    }
    HAL_DMA_IRQHandler(&hdma_dcmi);
}

uint32_t platform_camera_now_ms(void) { return HAL_GetTick(); }

uint64_t platform_camera_now_us(void)
{
    /* Only foreground calls this; service at least once per 49-day tick wrap. */
    static uint32_t last;
    static uint64_t upper;
    uint32_t now = HAL_GetTick();
    if (now < last) upper += (UINT64_C(1) << 32);
    last = now;
    return (upper + now) * 1000U;
}

uint32_t platform_camera_cache_enabled(void)
{
    return (SCB->CCR & SCB_CCR_DC_Msk) != 0U;
}

void platform_camera_buffer_prepare(void *address, uint32_t bytes)
{
    if (platform_camera_cache_enabled())
        SCB_CleanInvalidateDCache_by_Addr((uint32_t *)address, (int32_t)bytes);
    __DSB();
}

void platform_camera_buffer_complete(void *address, uint32_t bytes)
{
    __DSB();
    if (platform_camera_cache_enabled())
        SCB_InvalidateDCache_by_Addr((uint32_t *)address, (int32_t)bytes);
    __DSB();
}
