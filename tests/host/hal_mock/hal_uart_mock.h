#ifndef TL_HAL_UART_MOCK_H
#define TL_HAL_UART_MOCK_H

#include "usart.h"

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    HAL_StatusTypeDef next_rx_status;
    HAL_StatusTypeDef next_tx_status;
    uint32_t receive_calls;
    uint32_t transmit_calls;
    uint32_t abort_receive_calls;
    uint32_t clear_ore_calls;
    uint32_t sr_reads;
    uint32_t dr_reads;
    bool ore_pending;
    bool rxne_pending;
    bool tx_active;
    uint8_t *rx_target;
    uint8_t last_tx[96];
    uint16_t last_tx_size;
    uint32_t tick_ms;
} TlHalUartMock;

extern TlHalUartMock tl_hal_uart_mock;

void tl_hal_mock_reset(void);
void tl_hal_mock_raise_ore(uint32_t error_code, bool rxne_pending);
bool tl_hal_mock_dispatch_pending_ore(void);
void tl_hal_mock_deliver_byte(uint8_t byte);

#endif
