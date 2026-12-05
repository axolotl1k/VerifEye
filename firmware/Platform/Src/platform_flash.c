#include "platform_flash.h"

#include "main.h"
#include "spi.h"

#include <string.h>

#define SPI_CHUNK_SIZE  64U
#define SPI_TIMEOUT_MS  100U
#define SPI_RESUMABLE_TIMEOUT_MS  2U

static bool transfer(const uint8_t *tx, uint8_t *rx, size_t length, uint32_t timeout_ms)
{
    uint8_t tx_buffer[SPI_CHUNK_SIZE];
    uint8_t rx_buffer[SPI_CHUNK_SIZE];

    while (length > 0U)
    {
        const uint16_t chunk = (uint16_t)(
            length > SPI_CHUNK_SIZE ? SPI_CHUNK_SIZE : length
        );

        if (tx != NULL)
        {
            memcpy(tx_buffer, tx, chunk);
        }
        else
        {
            memset(tx_buffer, 0xFF, chunk);
        }

        if (HAL_SPI_TransmitReceive(&hspi2,
                                    tx_buffer,
                                    rx_buffer,
                                    chunk,
                                    timeout_ms) != HAL_OK)
        {
            return false;
        }

        if (rx != NULL)
        {
            memcpy(rx, rx_buffer, chunk);
            rx += chunk;
        }

        if (tx != NULL)
        {
            tx += chunk;
        }

        length -= chunk;
    }

    return true;
}

static bool platform_flash_transfer(const uint8_t *tx, uint8_t *rx, size_t length)
{
    return transfer(tx, rx, length, SPI_TIMEOUT_MS);
}

static bool platform_flash_resumable_transfer(const uint8_t *tx, uint8_t *rx, size_t length)
{
    return transfer(tx, rx, length, SPI_RESUMABLE_TIMEOUT_MS);
}

static void platform_flash_select(bool selected)
{
    HAL_GPIO_WritePin(
        FLASH_CS_GPIO_Port,
        FLASH_CS_Pin,
        selected ? GPIO_PIN_RESET : GPIO_PIN_SET
    );
}

static uint32_t platform_flash_get_time_ms(void)
{
    return HAL_GetTick();
}

static void platform_flash_delay_ms(uint32_t ms)
{
    HAL_Delay(ms);
}

static const w25q64_ops_t flash_ops = {
    .transfer = platform_flash_transfer,
    .select = platform_flash_select,
    .get_time_ms = platform_flash_get_time_ms,
    .delay_ms = platform_flash_delay_ms
};

const w25q64_ops_t *platform_flash_get_ops(void)
{
    return &flash_ops;
}

w25q64_ops_t platform_flash_resumable_ops(void (*wait_ms)(uint32_t))
{
    return (w25q64_ops_t){
        .transfer = platform_flash_resumable_transfer,
        .select = platform_flash_select,
        .get_time_ms = platform_flash_get_time_ms,
        .delay_ms = wait_ms
    };
}
