#ifndef TL_HOST_USART_H
#define TL_HOST_USART_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    HAL_OK = 0U,
    HAL_ERROR = 1U,
    HAL_BUSY = 2U,
    HAL_TIMEOUT = 3U
} HAL_StatusTypeDef;

typedef enum {
    HAL_UART_STATE_READY = 0x20U,
    HAL_UART_STATE_BUSY_RX = 0x22U,
    HAL_UART_STATE_BUSY_TX = 0x21U
} HAL_UART_StateTypeDef;

typedef struct {
    uint32_t ErrorCode;
    HAL_UART_StateTypeDef RxState;
    HAL_UART_StateTypeDef gState;
} UART_HandleTypeDef;

enum {
    HAL_UART_ERROR_NONE = 0x00000000U,
    HAL_UART_ERROR_PE = 0x00000001U,
    HAL_UART_ERROR_NE = 0x00000002U,
    HAL_UART_ERROR_FE = 0x00000004U,
    HAL_UART_ERROR_ORE = 0x00000008U
};

extern UART_HandleTypeDef huart1;

HAL_StatusTypeDef HAL_UART_Receive_IT(UART_HandleTypeDef *huart, uint8_t *data,
                                      uint16_t size);
HAL_StatusTypeDef HAL_UART_Transmit_IT(UART_HandleTypeDef *huart, uint8_t *data,
                                       uint16_t size);
HAL_StatusTypeDef HAL_UART_AbortReceive_IT(UART_HandleTypeDef *huart);
uint32_t HAL_GetTick(void);
void tl_hal_mock_clear_ore(UART_HandleTypeDef *huart);

#define __HAL_UART_CLEAR_OREFLAG(__HANDLE__) tl_hal_mock_clear_ore((__HANDLE__))

#endif
