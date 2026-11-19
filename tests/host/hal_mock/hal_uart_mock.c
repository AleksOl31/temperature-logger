#include "hal_uart_mock.h"

#include "nextion_stm32.h"

#include <assert.h>
#include <string.h>

UART_HandleTypeDef huart1;
TlHalUartMock tl_hal_uart_mock;

void tl_hal_mock_reset(void) {
    memset(&huart1, 0, sizeof(huart1));
    memset(&tl_hal_uart_mock, 0, sizeof(tl_hal_uart_mock));
    huart1.RxState = HAL_UART_STATE_READY;
    huart1.gState = HAL_UART_STATE_READY;
    tl_hal_uart_mock.next_rx_status = HAL_OK;
    tl_hal_uart_mock.next_tx_status = HAL_OK;
}

HAL_StatusTypeDef HAL_UART_Receive_IT(UART_HandleTypeDef *huart, uint8_t *data,
                                      uint16_t size) {
    HAL_StatusTypeDef status;
    assert(huart == &huart1 && data != NULL && size == 1U);
    ++tl_hal_uart_mock.receive_calls;
    status = tl_hal_uart_mock.next_rx_status;
    if (status == HAL_OK) {
        huart->ErrorCode = HAL_UART_ERROR_NONE;
        huart->RxState = HAL_UART_STATE_BUSY_RX;
        tl_hal_uart_mock.rx_target = data;
    }
    return status;
}

HAL_StatusTypeDef HAL_UART_Transmit_IT(UART_HandleTypeDef *huart, uint8_t *data,
                                       uint16_t size) {
    HAL_StatusTypeDef status;
    assert(huart == &huart1 && data != NULL && size != 0U);
    ++tl_hal_uart_mock.transmit_calls;
    status = tl_hal_uart_mock.next_tx_status;
    if (status == HAL_OK) {
        assert(size <= sizeof(tl_hal_uart_mock.last_tx));
        memcpy(tl_hal_uart_mock.last_tx, data, size);
        tl_hal_uart_mock.last_tx_size = size;
        tl_hal_uart_mock.tx_active = true;
    }
    return status;
}

HAL_StatusTypeDef HAL_UART_AbortReceive_IT(UART_HandleTypeDef *huart) {
    assert(huart == &huart1);
    ++tl_hal_uart_mock.abort_receive_calls;
    huart->RxState = HAL_UART_STATE_READY;
    tl_hal_uart_mock.rx_target = NULL;
    return HAL_OK;
}

uint32_t HAL_GetTick(void) {
    return tl_hal_uart_mock.tick_ms;
}

void tl_hal_mock_clear_ore(UART_HandleTypeDef *huart) {
    assert(huart == &huart1);
    ++tl_hal_uart_mock.clear_ore_calls;
    ++tl_hal_uart_mock.sr_reads;
    ++tl_hal_uart_mock.dr_reads;
    tl_hal_uart_mock.ore_pending = false;
    tl_hal_uart_mock.rxne_pending = false;
}

void tl_hal_mock_raise_ore(uint32_t error_code, bool rxne_pending) {
    huart1.ErrorCode = error_code | HAL_UART_ERROR_ORE;
    huart1.RxState = HAL_UART_STATE_READY;
    tl_hal_uart_mock.ore_pending = true;
    tl_hal_uart_mock.rxne_pending = rxne_pending;
    tl_hal_uart_mock.rx_target = NULL;
}

bool tl_hal_mock_dispatch_pending_ore(void) {
    uint32_t sr = 0U;
    if (!tl_hal_uart_mock.ore_pending) return false;
    if ((huart1.ErrorCode & HAL_UART_ERROR_PE) != 0U) sr |= 0x01U;
    if ((huart1.ErrorCode & HAL_UART_ERROR_FE) != 0U) sr |= 0x02U;
    if ((huart1.ErrorCode & HAL_UART_ERROR_NE) != 0U) sr |= 0x04U;
    if ((huart1.ErrorCode & HAL_UART_ERROR_ORE) != 0U) sr |= 0x08U;
    /* Model only the documented callback ordering, not the full STM32 HAL. */
    tl_nextion_stm32_uart_irq_entry(sr, 0x120U, 0x01U);
    tl_nextion_stm32_uart_error();
    tl_nextion_stm32_uart_irq_exit();
    return true;
}

void tl_hal_mock_deliver_byte(uint8_t byte) {
    assert(tl_hal_uart_mock.rx_target != NULL);
    *tl_hal_uart_mock.rx_target = byte;
    tl_hal_uart_mock.rx_target = NULL;
    huart1.RxState = HAL_UART_STATE_READY;
    tl_nextion_stm32_rx_complete();
}
