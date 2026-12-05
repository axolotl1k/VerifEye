#include "qp_board.h"
#include "qp_control_signals.h"
#include "qp_diagnostics.h"
#include "i2c.h"
#include "platform_perf.h"
#include <stdio.h>

static volatile uint32_t sccb_generation;
static uint8_t sccb_value;
static volatile bool camera_enabled;
static const QEvt camera_irq = QEVT_INITIALIZER(QP_CAM_IRQ_SIG);

void qp_board_camera_enable(void)
{
    HAL_NVIC_SetPriority(DCMI_IRQn, configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY, 0U);
    HAL_NVIC_SetPriority(DMA2_Stream1_IRQn, configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY, 0U);
    HAL_NVIC_SetPriority(I2C1_EV_IRQn, configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY, 0U);
    HAL_NVIC_SetPriority(I2C1_ER_IRQn, configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY, 0U);
    HAL_NVIC_ClearPendingIRQ(I2C1_EV_IRQn);
    HAL_NVIC_ClearPendingIRQ(I2C1_ER_IRQn);
    HAL_NVIC_EnableIRQ(I2C1_EV_IRQn);
    HAL_NVIC_EnableIRQ(I2C1_ER_IRQn);
    camera_enabled = true;
}

void qp_board_camera_boot(bool sensor_ready, bool inference_ready, uint32_t sensor_error)
{
    printf("CAMERA INIT status=%s sensor_error=%lu\r\nAI LIVE status=%s\r\n",
           sensor_ready ? "OK" : "ERROR", (unsigned long)sensor_error,
           inference_ready ? "OK" : "ERROR");
    fflush(stdout);
}

void qp_board_camera_irq(void)
{
    if (!camera_enabled) { return; }
    BaseType_t woken = pdFALSE;
    if (!QACTIVE_POST_X_FROM_ISR(qp_camera_ao, &camera_irq, 0U, &woken, NULL)) {
        qp_diag_count_drop(qp_camera_ao);
    }
    portYIELD_FROM_ISR(woken);
}

bool qp_board_sccb_start(const ov5640_config_step_t *setting, uint32_t generation)
{
    const uint16_t address = OV5640_SCCB_ADDR_7BIT << 1U;
    sccb_generation = generation;
    sccb_value = setting->value;
    const HAL_StatusTypeDef status = setting->kind == OV5640_CONFIG_WRITE ?
        HAL_I2C_Mem_Write_IT(&hi2c1, address, setting->reg, I2C_MEMADD_SIZE_16BIT, &sccb_value, 1U) :
        HAL_I2C_Mem_Read_IT(&hi2c1, address, setting->reg, I2C_MEMADD_SIZE_16BIT, &sccb_value, 1U);
    if (status == HAL_OK) { return true; }
    sccb_generation = 0U;
    return false;
}

void qp_board_sccb_abort(void)
{
    HAL_NVIC_DisableIRQ(I2C1_EV_IRQn);
    HAL_NVIC_DisableIRQ(I2C1_ER_IRQn);
    sccb_generation = 0U;
    (void)HAL_I2C_DeInit(&hi2c1);
    MX_I2C1_Init();
    HAL_NVIC_ClearPendingIRQ(I2C1_EV_IRQn);
    HAL_NVIC_ClearPendingIRQ(I2C1_ER_IRQn);
    HAL_NVIC_EnableIRQ(I2C1_EV_IRQn);
    HAL_NVIC_EnableIRQ(I2C1_ER_IRQn);
}

static void sccb_complete(bool ok)
{
    const uint32_t generation = sccb_generation;
    if (generation == 0U) { return; }
    sccb_generation = 0U;
    BaseType_t woken = pdFALSE;
    qp_sccb_done_evt_t *done = Q_NEW_FROM_ISR(qp_sccb_done_evt_t, QP_CAM_SCCB_DONE_SIG);
    done->generation = generation;
    done->value = sccb_value;
    done->ok = ok;
    QACTIVE_POST_FROM_ISR(qp_camera_ao, &done->super, &woken, NULL);
    portYIELD_FROM_ISR(woken);
}

void I2C1_EV_IRQHandler(void)
{
    HAL_I2C_EV_IRQHandler(&hi2c1);
}

void I2C1_ER_IRQHandler(void)
{
    HAL_I2C_ER_IRQHandler(&hi2c1);
}

void HAL_I2C_MemTxCpltCallback(I2C_HandleTypeDef *i2c)
{
    if (i2c == &hi2c1) { sccb_complete(true); }
}

void HAL_I2C_MemRxCpltCallback(I2C_HandleTypeDef *i2c)
{
    if (i2c == &hi2c1) { sccb_complete(true); }
}

void HAL_I2C_ErrorCallback(I2C_HandleTypeDef *i2c)
{
    if (i2c == &hi2c1) { sccb_complete(false); }
}
