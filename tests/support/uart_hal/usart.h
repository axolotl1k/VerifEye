#ifndef TEST_USART_H
#define TEST_USART_H

#include <stdint.h>

enum { HAL_OK, HAL_UART_STATE_READY, HAL_UART_STATE_BUSY_RX };
typedef struct { unsigned RxState; } UART_HandleTypeDef;
extern UART_HandleTypeDef huart2, huart3;

unsigned HAL_UART_Receive_IT(UART_HandleTypeDef *port, uint8_t *buffer, uint16_t count);
unsigned HAL_UART_Transmit(UART_HandleTypeDef *port, const uint8_t *buffer, uint16_t count, uint32_t timeout);
unsigned HAL_UART_Transmit_IT(UART_HandleTypeDef *port, const uint8_t *buffer, uint16_t count);
unsigned HAL_UART_AbortTransmit(UART_HandleTypeDef *port);
void HAL_UART_RxCpltCallback(UART_HandleTypeDef *port);
void HAL_UART_ErrorCallback(UART_HandleTypeDef *port);
void HAL_UART_TxCpltCallback(UART_HandleTypeDef *port);
uint32_t __get_PRIMASK(void);
void __disable_irq(void);
void __set_PRIMASK(uint32_t value);

#endif
