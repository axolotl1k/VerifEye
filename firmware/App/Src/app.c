#include "app.h"

#include "servo.h"
#include "photoresistor.h"
#include "button.h"
#include "backlight.h"
#include "w25q64.h"

#include "platform_servo.h"
#include "platform_adc.h"
#include "platform_buttons.h"
#include "platform_leds.h"
#include "platform_backlight.h"
#include "platform_flash.h"

#include "main.h"
#include "i2c.h"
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

#define W25Q64_EXPECTED_JEDEC_ID   (0xEF4017U)
#define FLASH_TEST_SECTOR_ADDR     (0x7F0000U)

#define U2_LINE_MAX_LEN 128

static uint8_t u2_rx_byte;
static char u2_line_buf[U2_LINE_MAX_LEN];
static uint16_t u2_line_pos;
static volatile bool u2_line_ready;

static servo_t servo;
static photoresistor_t photoresistor;
static backlight_t backlight;
static w25q64_t flash;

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
            if (u2_line_pos > 0U)
            {
                u2_line_buf[u2_line_pos] = '\0';
                u2_line_ready = true;
            }
        }
        else
        {
            if (u2_line_pos < (U2_LINE_MAX_LEN - 1U))
            {
                u2_line_buf[u2_line_pos++] = (char)u2_rx_byte;
            }
        }

        HAL_UART_Receive_IT(&huart2, &u2_rx_byte, 1U);
    }
}

static bool flash_run_self_test(uint32_t *out_id)
{
    uint32_t id = 0U;

    const bool id_read = w25q64_read_id(&flash, &id);

    if (out_id != NULL)
    {
        *out_id = id;
    }

    if (!id_read || id != W25Q64_EXPECTED_JEDEC_ID)
    {
        return false;
    }

    if (!w25q64_erase_sector(&flash, FLASH_TEST_SECTOR_ADDR))
    {
        return false;
    }

    const uint8_t pattern_tx[] = {
        0xDEU, 0xADU, 0xBEU, 0xEFU,
        0x01U, 0x02U, 0x03U, 0x04U
    };

    uint8_t pattern_rx[sizeof(pattern_tx)] = {0};

    if (!w25q64_program_page(&flash,
                             FLASH_TEST_SECTOR_ADDR,
                             pattern_tx,
                             sizeof(pattern_tx)))
    {
        return false;
    }

    if (!w25q64_read(&flash,
                     FLASH_TEST_SECTOR_ADDR,
                     pattern_rx,
                     sizeof(pattern_rx)))
    {
        return false;
    }

    return memcmp(pattern_tx, pattern_rx, sizeof(pattern_tx)) == 0;
}

static void camera_hw_powerup(void)
{
    HAL_GPIO_WritePin(CAM_PWDN_GPIO_Port, CAM_PWDN_Pin,
                      GPIO_PIN_RESET);
    HAL_Delay(10U);

    HAL_GPIO_WritePin(CAM_RESET_GPIO_Port, CAM_RESET_Pin,
                      GPIO_PIN_RESET);
    HAL_Delay(20U);

    HAL_GPIO_WritePin(CAM_RESET_GPIO_Port, CAM_RESET_Pin,
                      GPIO_PIN_SET);
    HAL_Delay(30U);
}

static bool camera_read_chip_id(uint16_t *out_id)
{
    if (out_id == NULL)
    {
        return false;
    }

    uint8_t high = 0U;
    uint8_t low = 0U;

    if (HAL_I2C_Mem_Read(&hi2c1,
                         OV5640_I2C_ADDR_HAL,
                         OV5640_REG_CHIP_ID_HIGH,
                         I2C_MEMADD_SIZE_16BIT,
                         &high, 1U, 100U) != HAL_OK)
    {
        return false;
    }

    if (HAL_I2C_Mem_Read(&hi2c1,
                         OV5640_I2C_ADDR_HAL,
                         OV5640_REG_CHIP_ID_LOW,
                         I2C_MEMADD_SIZE_16BIT,
                         &low, 1U, 100U) != HAL_OK)
    {
        return false;
    }

    *out_id = ((uint16_t)high << 8) | low;

    return true;
}

bool app_init(void)
{
    if (!w25q64_init(&flash, platform_flash_get_ops()))
    {
        return false;
    }

    if (!servo_init(&servo, platform_servo_set_pulse_us))
    {
        return false;
    }

    if (!photoresistor_init(&photoresistor,
                            platform_adc_read_raw,
                            3300U))
    {
        return false;
    }

    if (!backlight_init(&backlight,
                         platform_backlight_set_pulse_ticks,
                         platform_backlight_get_period_ticks()))
    {
        return false;
    }

    if (!backlight_set_percent(&backlight, 25U))
    {
        return false;
    }

    if (!platform_backlight_start())
    {
        return false;
    }

    if (!servo_set_angle(&servo, 90U))
    {
        return false;
    }

    platform_leds_set(false, false, false);

    camera_hw_powerup();

    uint16_t cam_id = 0U;
    camera_online = camera_read_chip_id(&cam_id) &&
                    cam_id == OV5640_CHIP_ID;

    uint32_t flash_id = 0U;
    const bool flash_ok = flash_run_self_test(&flash_id);

    const bool uart_ok =
        HAL_UART_Receive_IT(&huart2, &u2_rx_byte, 1U) == HAL_OK;

    printf("\r\n");
    printf("====================================================\r\n");
    printf("           VerifEye Embedded Core (STM32F767)       \r\n");
    printf("                  Hello from STM32                  \r\n");
    printf("====================================================\r\n");

    printf(" [I2C1] Camera OV5640   : %s (ID: 0x%04X)\r\n",
           camera_online ? "READY" : "ERROR",
           (unsigned int)cam_id);

    printf(" [SPI2] Flash W25Q64JV  : %s (ID: 0x%06lX)\r\n",
           flash_ok ? "PASSED" : "FAILED",
           (unsigned long)flash_id);

    printf(" [UART] USART2 (FTDI)   : %s (115200 8N1)\r\n",
           uart_ok ? "RX STARTED" : "ERROR");

    printf(" [UART] USART3 (ST-LINK): DIAGNOSTIC OUTPUT\r\n");
    printf("====================================================\r\n");

    if (camera_online && flash_ok && uart_ok)
    {
        printf(" Bring-up checks passed. Starting application loop.\r\n\r\n");
    }
    else
    {
        printf(" Bring-up completed with device errors.\r\n\r\n");
    }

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

    /*
     * Поточна реалізація UART ще потребує окремого виправлення:
     * callback і основний цикл використовують спільний буфер.
     */
    if (u2_line_ready)
    {
        printf("\r\n+--------------------------------------------------+\r\n");
        printf("| [USART2 RX] %-36s |\r\n", u2_line_buf);
        printf("+--------------------------------------------------+\r\n");
        fflush(stdout);

        const char echo_prefix[] = "STM32 Received: ";

        HAL_UART_Transmit(&huart2,
                          (uint8_t *)echo_prefix,
                          (uint16_t)strlen(echo_prefix),
                          50U);

        HAL_UART_Transmit(&huart2,
                          (uint8_t *)u2_line_buf,
                          (uint16_t)strlen(u2_line_buf),
                          50U);

        HAL_UART_Transmit(&huart2,
                          (uint8_t *)"\r\n",
                          2U,
                          50U);

        u2_line_pos = 0U;
        u2_line_ready = false;
    }

    if ((uint32_t)(now_ms - last_status_block_ms) >= 2000U)
    {
        last_status_block_ms = now_ms;

        platform_leds_set(led_step == 0U,
                          led_step == 1U,
                          led_step == 2U);

        backlight_high = !backlight_high;
        const uint8_t percent = backlight_high ? 75U : 25U;

        const bool backlight_ok =
            backlight_set_percent(&backlight, percent);

        uint16_t photo_raw = 0U;
        uint16_t photo_mv = 0U;

        const bool photo_ok =
            photoresistor_read(&photoresistor, &photo_raw, &photo_mv);

        uint16_t cam_id = 0U;
        const bool cam_ok = camera_read_chip_id(&cam_id) &&
                            cam_id == OV5640_CHIP_ID;

        uint32_t flash_id = 0U;
        const bool flash_ok = w25q64_read_id(&flash, &flash_id) &&
                              flash_id == W25Q64_EXPECTED_JEDEC_ID;

        printf("\r\n=== [SYSTEM STATUS REPORT | T=%lu ms] ===\r\n",
               (unsigned long)now_ms);

        if (photo_ok)
        {
            printf("  ADC Photo  : OK (Raw: %u | %u mV)\r\n",
                   (unsigned int)photo_raw,
                   (unsigned int)photo_mv);
        }
        else
        {
            printf("  ADC Photo  : ERROR\r\n");
        }

        printf("  Backlight  : %s (Duty: %u%%)\r\n",
               backlight_ok ? "OK" : "ERROR",
               (unsigned int)percent);

        printf("  Test LED   : Step %u\r\n",
               (unsigned int)led_step);

        if (cam_ok)
        {
            printf("  Camera I2C : OK (Chip ID: 0x%04X)\r\n",
                   (unsigned int)cam_id);
        }
        else
        {
            printf("  Camera I2C : ERROR (Chip ID: 0x%04X)\r\n",
                   (unsigned int)cam_id);
        }

        if (flash_ok)
        {
            printf("  Flash SPI  : OK (JEDEC: 0x%06lX)\r\n",
                   (unsigned long)flash_id);
        }
        else
        {
            printf("  Flash SPI  : ERROR (JEDEC: 0x%06lX)\r\n",
                   (unsigned long)flash_id);
        }

        printf("==========================================\r\n");
        fflush(stdout);

        led_step = (uint8_t)((led_step + 1U) % 4U);
    }
}