#ifndef TL_RS485_STM32_H
#define TL_RS485_STM32_H

#include "rs485_transport.h"

#include <stdint.h>

void tl_rs485_stm32_init(uint32_t now_us);
void tl_rs485_stm32_poll(uint32_t now_us);
TlRs485Transport *tl_rs485_stm32_transport(void);

void tl_rs485_stm32_uart_dma_rx_complete(void);
void tl_rs485_stm32_uart_dma_rx_half_complete(void);
void tl_rs485_stm32_uart_tx_complete(uint32_t now_us);
void tl_rs485_stm32_uart_error(void);
void tl_rs485_stm32_uart_rx_abort_complete(void);
void tl_rs485_stm32_uart_tx_abort_complete(uint32_t now_us);

#endif
