/* Test-only F767 HAL/register surface for exercising the real Platform adapter. */
#ifndef CAMERA_TEST_HAL_H
#define CAMERA_TEST_HAL_H
#include <stdint.h>
#include <stddef.h>

typedef enum { HAL_OK, HAL_ERROR, HAL_BUSY, HAL_TIMEOUT } HAL_StatusTypeDef;
typedef struct { uint32_t CR, IER, RISR, MISR, DR; } DCMI_TypeDef;
typedef struct { uint32_t CR, FCR, NDTR; } DMA_Stream_TypeDef;
typedef struct { uint32_t LISR; } DMA_TypeDef;
typedef struct { uint32_t CCR; } SCB_Type;
typedef struct { uint32_t CTRL, LAR, CYCCNT; } DWT_Type;
typedef struct { uint32_t DEMCR; } CoreDebug_Type;
typedef struct { uint32_t unused; } I2C_HandleTypeDef;
typedef struct DMA_HandleTypeDef DMA_HandleTypeDef;
struct DMA_HandleTypeDef {
    DMA_Stream_TypeDef *Instance;
    struct { uint32_t Mode, PeriphDataAlignment, MemDataAlignment; } Init;
    uint32_t State, ErrorCode;
    void (*XferCpltCallback)(DMA_HandleTypeDef *);
};
typedef struct {
    DCMI_TypeDef *Instance;
    DMA_HandleTypeDef *DMA_Handle;
    struct { uint32_t PCKPolarity, HSPolarity, VSPolarity, ExtendedDataMode, JPEGMode; } Init;
    uint32_t ErrorCode;
} DCMI_HandleTypeDef;

extern DCMI_TypeDef test_dcmi;
extern DMA_Stream_TypeDef test_dma_stream;
extern DMA_TypeDef test_dma;
extern SCB_Type test_scb;
extern DWT_Type test_dwt;
extern CoreDebug_Type test_core_debug;
extern uint32_t SystemCoreClock;
extern DCMI_HandleTypeDef hdcmi;
extern DMA_HandleTypeDef hdma_dcmi;
extern I2C_HandleTypeDef hi2c1;
#define DCMI (&test_dcmi)
#define DMA2_Stream1 (&test_dma_stream)
#define DMA2 (&test_dma)
#define SCB (&test_scb)
#define DWT (&test_dwt)
#define CoreDebug (&test_core_debug)
#define DWT_CTRL_CYCCNTENA_Msk 1U
#define CoreDebug_DEMCR_TRCENA_Msk (1U << 24)
#define DCMI_IRQn 78U
#define DMA2_Stream1_IRQn 57U
#define GPIO_PIN_RESET 0U
#define GPIO_PIN_SET 1U
#define CAM_PWDN_GPIO_Port 1U
#define CAM_PWDN_Pin 11U
#define CAM_RESET_GPIO_Port 1U
#define CAM_RESET_Pin 10U
#define I2C_MEMADD_SIZE_16BIT 2U
#define DMA_NORMAL 0U
#define DMA_PDATAALIGN_WORD 2U
#define DMA_MDATAALIGN_WORD 2U
#define DCMI_PCKPOLARITY_RISING 1U
#define DCMI_HSPOLARITY_LOW 0U
#define DCMI_HSPOLARITY_HIGH (1U << 6)
#define DCMI_VSPOLARITY_HIGH 1U
#define DCMI_EXTEND_DATA_8B 0U
#define DCMI_JPEG_DISABLE 0U
#define HAL_DMA_STATE_READY 1U
#define HAL_DMA_STATE_BUSY 2U
#define DCMI_CR_CAPTURE 1U
#define DCMI_CR_ENABLE 0x4000U
#define DCMI_MODE_SNAPSHOT 2U
#define DMA_SxCR_EN 1U
#define DMA_IT_TC 16U
#define DMA_IT_HT 8U
#define DMA_IT_TE 4U
#define DMA_IT_DME 2U
#define DMA_IT_FE 128U
#define DMA_FLAG_FEIF1_5 (1U << 6)
#define DMA_FLAG_DMEIF1_5 (1U << 8)
#define DMA_FLAG_TEIF1_5 (1U << 9)
#define DMA_FLAG_HTIF1_5 (1U << 10)
#define DMA_FLAG_TCIF1_5 (1U << 11)
#define DCMI_IT_FRAME 1U
#define DCMI_IT_OVR 2U
#define DCMI_IT_ERR 4U
#define DCMI_IT_VSYNC 8U
#define DCMI_IT_LINE 16U
#define DCMI_FLAG_FRAMERI DCMI_IT_FRAME
#define DCMI_FLAG_OVRRI DCMI_IT_OVR
#define DCMI_FLAG_ERRRI DCMI_IT_ERR
#define HAL_DCMI_ERROR_NONE 0U
#define HAL_DCMI_ERROR_OVR 1U
#define HAL_DCMI_ERROR_SYNC 2U
#define HAL_DMA_ERROR_NONE 0U
#define HAL_DMA_ERROR_TE 1U
#define HAL_DMA_ERROR_FE 2U
#define HAL_DMA_ERROR_DME 4U
#define SCB_CCR_DC_Msk (1U << 16)

#define __HAL_DCMI_CLEAR_FLAG(h, flags) do { (h)->Instance->RISR &= ~(flags); (h)->Instance->MISR &= ~(flags); } while (0)
#define __HAL_DMA_CLEAR_FLAG(h, flags) do { (void)(h); DMA2->LISR &= ~(flags); } while (0)
#define __HAL_DCMI_ENABLE_IT(h, flags) ((h)->Instance->IER |= (flags))
#define __HAL_DCMI_DISABLE_IT(h, flags) ((h)->Instance->IER &= ~(flags))
#define __HAL_DMA_DISABLE_IT(h, flags) do { (h)->Instance->CR &= ~((flags) & ~DMA_IT_FE); (h)->Instance->FCR &= ~((flags) & DMA_IT_FE); } while (0)
#define __HAL_DMA_GET_COUNTER(h) ((h)->Instance->NDTR)
#define __HAL_DCMI_DISABLE(h) ((h)->Instance->CR &= ~DCMI_CR_ENABLE)
#define __HAL_DMA_DISABLE(h) ((h)->Instance->CR &= ~DMA_SxCR_EN)
#define __HAL_RCC_DCMI_FORCE_RESET() test_dcmi_reset()
#define __HAL_RCC_DCMI_RELEASE_RESET() ((void)0)
uint32_t __get_PRIMASK(void);
void __set_PRIMASK(uint32_t value);
void __disable_irq(void);
#define __DMB() ((void)0)
#define __DSB() ((void)0)
#define __ISB() ((void)0)
void test_dcmi_reset(void);
void HAL_NVIC_EnableIRQ(uint32_t irq);
void HAL_NVIC_DisableIRQ(uint32_t irq);
void HAL_NVIC_ClearPendingIRQ(uint32_t irq);
uint32_t HAL_GetTick(void);
void HAL_Delay(uint32_t ms);
void HAL_GPIO_WritePin(uint32_t port, uint32_t pin, uint32_t value);
HAL_StatusTypeDef HAL_I2C_Mem_Write(I2C_HandleTypeDef *, uint16_t, uint16_t, uint16_t, uint8_t *, uint16_t, uint32_t);
HAL_StatusTypeDef HAL_I2C_Mem_Read(I2C_HandleTypeDef *, uint16_t, uint16_t, uint16_t, uint8_t *, uint16_t, uint32_t);
HAL_StatusTypeDef HAL_DCMI_Init(DCMI_HandleTypeDef *);
HAL_StatusTypeDef HAL_DMA_Init(DMA_HandleTypeDef *);
HAL_StatusTypeDef HAL_DCMI_Stop(DCMI_HandleTypeDef *);
HAL_StatusTypeDef HAL_DCMI_Start_DMA(DCMI_HandleTypeDef *, uint32_t, uint32_t, uint32_t);
void HAL_DCMI_IRQHandler(DCMI_HandleTypeDef *);
void HAL_DMA_IRQHandler(DMA_HandleTypeDef *);
void HAL_DCMI_FrameEventCallback(DCMI_HandleTypeDef *);
void HAL_DCMI_ErrorCallback(DCMI_HandleTypeDef *);
void SCB_CleanInvalidateDCache_by_Addr(uint32_t *, int32_t);
void SCB_InvalidateDCache_by_Addr(uint32_t *, int32_t);
#endif
