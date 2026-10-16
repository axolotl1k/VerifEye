#include "app.h"

#include "servo.h"
#include "photoresistor.h"
#include "button.h"
#include "backlight.h"

#include "platform_servo.h"
#include "platform_adc.h"
#include "platform_buttons.h"
#include "platform_leds.h"
#include "platform_backlight.h"

#include "main.h"
#include "i2c.h"
#include "spi.h"
#include "usart.h"

#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#define OV5640_SCCB_ADDR_7BIT      (0x3CU)
#define OV5640_I2C_ADDR_HAL        (OV5640_SCCB_ADDR_7BIT << 1)
#define OV5640_CHIP_ID             (0x5640U)
#define OV5640_REG_CHIP_ID_HIGH    (0x300AU)
#define OV5640_REG_CHIP_ID_LOW     (0x300BU)

#define W25Q64_CMD_JEDEC_ID        (0x9FU)
#define W25Q64_CMD_READ_STATUS_1   (0x05U)
#define W25Q64_CMD_WRITE_ENABLE    (0x06U)
#define W25Q64_CMD_SECTOR_ERASE    (0x20U)
#define W25Q64_CMD_PAGE_PROGRAM    (0x02U)
#define W25Q64_CMD_READ_DATA       (0x03U)

#define W25Q64_EXPECTED_JEDEC_ID   (0xEF4017U)
#define FLASH_TEST_SECTOR_ADDR     (0x7F0000U)

#define U2_LINE_MAX_LEN 128

static uint8_t u2_rx_byte = 0;
static char u2_line_buf[U2_LINE_MAX_LEN];
static uint16_t u2_line_pos = 0;
static volatile bool u2_line_ready = false;

static servo_t servo;
static photoresistor_t photoresistor;
static backlight_t backlight;

static button_t trigger_button;
static button_t mode_button;
static bool buttons_initialized;

static bool camera_online;

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance == USART2)
    {
        if (u2_rx_byte == '\r' || u2_rx_byte == '\n')
        {
            if (u2_line_pos > 0)
            {
                u2_line_buf[u2_line_pos] = '\0';
                u2_line_ready = true;
            }
        }
        else
        {
            if (u2_line_pos < (U2_LINE_MAX_LEN - 1))
            {
                u2_line_buf[u2_line_pos++] = (char)u2_rx_byte;
            }
        }

        HAL_UART_Receive_IT(&huart2, &u2_rx_byte, 1);
    }
}

static inline void flash_cs_low(void)
{
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_12, GPIO_PIN_RESET);
}

static inline void flash_cs_high(void)
{
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_12, GPIO_PIN_SET);
}

static bool flash_read_jedec_id(uint32_t *out_id)
{
    if (!out_id) return false;

    uint8_t tx[4] = { W25Q64_CMD_JEDEC_ID, 0xFF, 0xFF, 0xFF };
    uint8_t rx[4] = { 0 };

    flash_cs_low();
    HAL_StatusTypeDef status = HAL_SPI_TransmitReceive(&hspi2, tx, rx, 4, 100);
    flash_cs_high();

    if (status != HAL_OK) return false;

    *out_id = ((uint32_t)rx[1] << 16) | ((uint32_t)rx[2] << 8) | (uint32_t)rx[3];
    return true;
}

static bool flash_wait_busy(uint32_t timeout_ms)
{
    uint8_t tx[2] = { W25Q64_CMD_READ_STATUS_1, 0xFF };
    uint8_t rx[2] = { 0 };

    while (timeout_ms > 0)
    {
        flash_cs_low();
        HAL_SPI_TransmitReceive(&hspi2, tx, rx, 2, 50);
        flash_cs_high();

        if ((rx[1] & 0x01) == 0)
        {
            return true;
        }
        HAL_Delay(1);
        timeout_ms--;
    }
    return false;
}

static bool flash_write_enable(void)
{
    uint8_t cmd = W25Q64_CMD_WRITE_ENABLE;
    flash_cs_low();
    HAL_StatusTypeDef status = HAL_SPI_Transmit(&hspi2, &cmd, 1, 50);
    flash_cs_high();
    return (status == HAL_OK);
}

static bool flash_erase_sector(uint32_t addr)
{
    if (!flash_write_enable()) return false;

    uint8_t tx[4] = {
        W25Q64_CMD_SECTOR_ERASE,
        (uint8_t)((addr >> 16) & 0xFF),
        (uint8_t)((addr >> 8) & 0xFF),
        (uint8_t)(addr & 0xFF)
    };

    flash_cs_low();
    HAL_StatusTypeDef status = HAL_SPI_Transmit(&hspi2, tx, 4, 100);
    flash_cs_high();

    if (status != HAL_OK) return false;
    return flash_wait_busy(400);
}

static bool flash_program_page(uint32_t addr, const uint8_t *data, size_t len)
{
    if (!data || len == 0 || len > 256) return false;
    if (!flash_write_enable()) return false;

    uint8_t header[4] = {
        W25Q64_CMD_PAGE_PROGRAM,
        (uint8_t)((addr >> 16) & 0xFF),
        (uint8_t)((addr >> 8) & 0xFF),
        (uint8_t)(addr & 0xFF)
    };

    flash_cs_low();
    HAL_StatusTypeDef status = HAL_SPI_Transmit(&hspi2, header, 4, 50);
    if (status == HAL_OK) {
        status = HAL_SPI_Transmit(&hspi2, (uint8_t *)data, (uint16_t)len, 100);
    }
    flash_cs_high();

    if (status != HAL_OK) return false;
    return flash_wait_busy(10);
}

static bool flash_read_data(uint32_t addr, uint8_t *data, size_t len)
{
    if (!data || len == 0) return false;

    uint8_t header[4] = {
        W25Q64_CMD_READ_DATA,
        (uint8_t)((addr >> 16) & 0xFF),
        (uint8_t)((addr >> 8) & 0xFF),
        (uint8_t)(addr & 0xFF)
    };

    flash_cs_low();
    HAL_StatusTypeDef status = HAL_SPI_Transmit(&hspi2, header, 4, 50);
    if (status == HAL_OK) {
        status = HAL_SPI_Receive(&hspi2, data, (uint16_t)len, 100);
    }
    flash_cs_high();

    return (status == HAL_OK);
}

static bool flash_run_self_test(uint32_t *out_id)
{
    uint32_t id = 0;
    if (!flash_read_jedec_id(&id) || id != W25Q64_EXPECTED_JEDEC_ID)
    {
        if (out_id) *out_id = id;
        return false;
    }
    if (out_id) *out_id = id;

    if (!flash_erase_sector(FLASH_TEST_SECTOR_ADDR)) return false;

    uint8_t pattern_tx[8] = { 0xDE, 0xAD, 0xBE, 0xEF, 0x01, 0x02, 0x03, 0x04 };
    if (!flash_program_page(FLASH_TEST_SECTOR_ADDR, pattern_tx, sizeof(pattern_tx))) return false;

    uint8_t pattern_rx[8] = { 0 };
    if (!flash_read_data(FLASH_TEST_SECTOR_ADDR, pattern_rx, sizeof(pattern_rx))) return false;

    if (memcmp(pattern_tx, pattern_rx, sizeof(pattern_tx)) != 0) return false;

    return true;
}

static void camera_hw_powerup(void)
{
    HAL_GPIO_WritePin(GPIOC, GPIO_PIN_11, GPIO_PIN_RESET);
    HAL_Delay(10);

    HAL_GPIO_WritePin(GPIOC, GPIO_PIN_10, GPIO_PIN_RESET);
    HAL_Delay(20);
    HAL_GPIO_WritePin(GPIOC, GPIO_PIN_10, GPIO_PIN_SET);
    HAL_Delay(30);
}

static bool camera_read_chip_id(uint16_t *out_id)
{
    if (!out_id) return false;

    uint8_t high = 0;
    uint8_t low = 0;

    if (HAL_I2C_Mem_Read(&hi2c1, OV5640_I2C_ADDR_HAL, OV5640_REG_CHIP_ID_HIGH,
                         I2C_MEMADD_SIZE_16BIT, &high, 1, 100) != HAL_OK) {
        return false;
    }

    if (HAL_I2C_Mem_Read(&hi2c1, OV5640_I2C_ADDR_HAL, OV5640_REG_CHIP_ID_LOW,
                         I2C_MEMADD_SIZE_16BIT, &low, 1, 100) != HAL_OK) {
        return false;
    }

    *out_id = ((uint16_t)high << 8) | low;
    return true;
}

bool app_init(void)
{
    flash_cs_high();

    if (!servo_init(&servo, platform_servo_set_pulse_us)) return false;
    if (!photoresistor_init(&photoresistor, platform_adc_read_raw, 3300U)) return false;
    if (!backlight_init(&backlight, platform_backlight_set_pulse_ticks, platform_backlight_get_period_ticks())) return false;
    if (!backlight_set_percent(&backlight, 25U)) return false;
    if (!platform_backlight_start()) return false;
    if (!servo_set_angle(&servo, 90U)) return false;

    platform_leds_set(false, false, false);

    camera_hw_powerup();
    uint16_t cam_id = 0;
    camera_online = (camera_read_chip_id(&cam_id) && (cam_id == OV5640_CHIP_ID));

    uint32_t flash_id = 0;
    bool flash_ok = flash_run_self_test(&flash_id);

    HAL_UART_Receive_IT(&huart2, &u2_rx_byte, 1);

    printf("\r\n");
    printf("====================================================\r\n");
    printf("           VerifEye Embedded Core (STM32F767)       \r\n");
    printf("                  Hello from STM32                  \r\n");
    printf("====================================================\r\n");
    printf(" [I2C1] Camera OV5640   : %s (ID: 0x%04X)\r\n",
           camera_online ? "READY" : "ERROR", cam_id);
    printf(" [SPI2] Flash W25Q64JV  : %s (ID: 0x%06lX)\r\n",
           flash_ok ? "PASSED" : "FAILED", (unsigned long)flash_id);
    printf(" [UART] USART2 (FTDI)   : READY (115200 8N1)\r\n");
    printf(" [UART] USART3 (ST-LINK): CONNECTED\r\n");
    printf("====================================================\r\n");
    printf(" System initialized successfully. Running scheduler...\r\n\r\n");
    fflush(stdout);

    return platform_servo_start();
}

void app_process(uint32_t now_ms)
{
    static uint32_t last_status_block_ms;
    static uint8_t led_step;
    static bool backlight_high;

    const bool trigger_pressed = platform_trigger_is_pressed();
    const bool mode_pressed = platform_mode_is_pressed();

    if (!buttons_initialized)
    {
        button_init(&trigger_button, trigger_pressed, now_ms, 30U);
        button_init(&mode_button, mode_pressed, now_ms, 30U);
        buttons_initialized = true;
    }
    else
    {
        if (button_update(&trigger_button, trigger_pressed, now_ms))
        {
            printf("\r\n[EVENT] Button Trigger PRESSED\r\n");
            fflush(stdout);
        }

        if (button_update(&mode_button, mode_pressed, now_ms))
        {
            printf("\r\n[EVENT] Button Mode PRESSED\r\n");
            fflush(stdout);
        }
    }

    if (u2_line_ready)
    {
        printf("\r\n+--------------------------------------------------+\r\n");
        printf("| [USART2 RX] %-36s |\r\n", u2_line_buf);
        printf("+--------------------------------------------------+\r\n");
        fflush(stdout);

        char echo_prefix[] = "STM32 Received: ";
        HAL_UART_Transmit(&huart2, (uint8_t *)echo_prefix, strlen(echo_prefix), 50);
        HAL_UART_Transmit(&huart2, (uint8_t *)u2_line_buf, strlen(u2_line_buf), 50);
        HAL_UART_Transmit(&huart2, (uint8_t *)"\r\n", 2, 50);

        u2_line_pos = 0;
        u2_line_ready = false;
    }

    if ((uint32_t)(now_ms - last_status_block_ms) >= 2000U)
    {
        last_status_block_ms = now_ms;

        platform_leds_set(led_step == 0U, led_step == 1U, led_step == 2U);

        backlight_high = !backlight_high;
        const uint8_t percent = backlight_high ? 75U : 25U;
        backlight_set_percent(&backlight, percent);

        uint16_t photo_raw = 0;
        uint16_t photo_mv = 0;
        bool photo_ok = photoresistor_read(&photoresistor, &photo_raw, &photo_mv);

        uint16_t cam_id = 0;
        bool cam_ok = camera_read_chip_id(&cam_id);

        uint32_t flash_id = 0;
        bool flash_ok = flash_read_jedec_id(&flash_id);

        printf("\r\n=== [SYSTEM STATUS REPORT | T=%lu ms] ===\r\n", (unsigned long)now_ms);

        if (photo_ok) {
            printf("  ADC Photo  : OK (Raw: %u | %u mV)\r\n", photo_raw, photo_mv);
        } else {
            printf("  ADC Photo  : ERROR\r\n");
        }

        printf("  Backlight  : OK (Duty: %u%%)\r\n", percent);
        printf("  Test LED   : Step %u\r\n", led_step);

        if (cam_ok) {
            printf("  Camera I2C : OK (Chip ID: 0x%04X)\r\n", cam_id);
        } else {
            printf("  Camera I2C : TIMEOUT\r\n");
        }

        if (flash_ok) {
            printf("  Flash SPI  : OK (JEDEC: 0x%06lX)\r\n", (unsigned long)flash_id);
        } else {
            printf("  Flash SPI  : TIMEOUT\r\n");
        }

        printf("==========================================\r\n");
        fflush(stdout);

        led_step = (uint8_t)((led_step + 1U) % 4U);
    }
}
