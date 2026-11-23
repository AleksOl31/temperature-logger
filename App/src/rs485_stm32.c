#include "rs485_stm32.h"
#include "rs485_dma_rx.h"

#include "main.h"
#include "microsecond_time.h"
#include "usart.h"

static TlRs485Transport rs485;
static TlRs485DmaRx dma_rx;
static bool dma_rx_running;
static bool rx_resume_after_tx;
static bool dma_recovery_start_pending;

static void drain_dma(bool deliver);

static TlRs485PortStatus port_status(HAL_StatusTypeDef status) {
    if (status == HAL_OK) return TL_RS485_PORT_OK;
    return status == HAL_BUSY ? TL_RS485_PORT_BUSY : TL_RS485_PORT_ERROR;
}

static void set_direction(void *context, bool transmit) {
    (void)context;
    /* PB4 drives tied DE and /RE: high is driver enabled/receiver disabled. */
    if (transmit) {
        /* `direction_tx` has already changed in the transport.  Drain valid
           receiver data before disabling MAX3485 RO, so an unread request is
           not silently reclassified as our own TX interval. */
        drain_dma(true);
    } else {
        /* TC has been observed, PB4 is still HIGH here.  Discard every byte
           DMA has published while RO was disabled before enabling RO again.
           Nothing after the GPIO write below is discarded. */
        drain_dma(false);
    }
    HAL_GPIO_WritePin(RS485_DE_RE_GPIO_Port, RS485_DE_RE_Pin,
                      transmit ? GPIO_PIN_SET : GPIO_PIN_RESET);
    if (!transmit && dma_rx_running) rx_resume_after_tx = true;
}

static TlRs485PortStatus start_tx(void *context, const uint8_t *bytes, uint16_t length) {
    (void)context;
    return port_status(HAL_UART_Transmit_IT(&huart6, (uint8_t *)bytes, length));
}

static TlRs485PortStatus start_rx(void *context) {
    HAL_StatusTypeDef result;
    (void)context;
    if (dma_rx_running) {
        if (rx_resume_after_tx) {
            rx_resume_after_tx = false;
            tl_rs485_transport_dma_rx_restarted_after_tx(&rs485);
        }
        return TL_RS485_PORT_OK;
    }
    tl_rs485_dma_rx_init(&dma_rx);
    result = HAL_UART_Receive_DMA(&huart6, dma_rx.bytes, TL_RS485_DMA_RX_BUFFER_BYTES);
    tl_rs485_transport_dma_rx_start(&rs485, port_status(result));
    if (result == HAL_OK) dma_rx_running = true;
    if (dma_recovery_start_pending) {
        tl_rs485_transport_dma_rx_recovery(&rs485, result == HAL_OK);
        dma_recovery_start_pending = false;
    }
    return port_status(result);
}

static TlRs485PortStatus abort_tx(void *context) {
    (void)context;
    return port_status(HAL_UART_AbortTransmit_IT(&huart6));
}

void tl_rs485_stm32_init(uint32_t now_us) {
    const TlRs485Port port = { NULL, set_direction, start_tx, start_rx, abort_tx };
    tl_rs485_dma_rx_init(&dma_rx);
    dma_rx_running = false;
    rx_resume_after_tx = false;
    dma_recovery_start_pending = false;
    tl_rs485_transport_init(&rs485, &port, now_us, TL_RS485_UART_BAUD);
}

static uint32_t dma_producer_total(void) {
    uint32_t before;
    uint32_t after;
    uint16_t remaining;
    do {
        before = dma_rx.completed_cycles;
        remaining = (uint16_t)__HAL_DMA_GET_COUNTER(&hdma_usart6_rx);
        after = dma_rx.completed_cycles;
    } while (before != after);
    if (remaining > TL_RS485_DMA_RX_BUFFER_BYTES) remaining = TL_RS485_DMA_RX_BUFFER_BYTES;
    return before * TL_RS485_DMA_RX_BUFFER_BYTES +
           (TL_RS485_DMA_RX_BUFFER_BYTES - remaining);
}

static void forward_rx_byte(void *context, uint8_t byte) {
    tl_rs485_transport_rx_byte((TlRs485Transport *)context, byte);
}

static void drain_dma(bool deliver) {
    uint32_t overrun = 0U;
    uint32_t discarded = 0U;
    size_t bytes;
    if (!dma_rx_running) return;
    bytes = tl_rs485_dma_rx_drain(&dma_rx, dma_producer_total(), deliver,
                                  forward_rx_byte, &rs485, &overrun, &discarded);
    if (deliver) tl_rs485_transport_dma_rx_bytes(&rs485, (uint32_t)bytes);
    if (overrun != 0U) tl_rs485_transport_dma_rx_overrun(&rs485, overrun);
    if (discarded != 0U) tl_rs485_transport_dma_rx_discarded(&rs485, discarded);
}

void tl_rs485_stm32_poll(uint32_t now_us) {
    /* DMA continues while PB4 is HIGH.  Those samples are deliberately
       discarded: MAX3485 RO is not a valid source while its receiver is off. */
    drain_dma(!tl_rs485_transport_tx_active(&rs485));
    tl_rs485_transport_poll(&rs485, now_us);
    if (tl_rs485_transport_tx_active(&rs485)) {
        drain_dma(false);
    } else {
        /* set_direction(false) has already consumed the TX interval while
           PB4 was HIGH.  This delivers even a first byte that arrived just
           after PB4 became LOW. */
        drain_dma(true);
    }
}
TlRs485Transport *tl_rs485_stm32_transport(void) { return &rs485; }

void tl_rs485_stm32_uart_dma_rx_complete(void) {
    tl_rs485_dma_rx_complete_cycle(&dma_rx);
}

void tl_rs485_stm32_uart_dma_rx_half_complete(void) {
    /* The main loop reads NDTR; HT exists solely as a HAL/DMA progress point.
       No parser or copying work is done in the IRQ. */
}

void tl_rs485_stm32_uart_tx_complete(uint32_t now_us) {
    tl_rs485_transport_tx_complete(&rs485, now_us);
}

void tl_rs485_stm32_uart_error(void) {
    uint32_t error = huart6.ErrorCode;
    /* F4 clears ORE (and the associated receive error flags) by SR then DR.
       Do it before an RXNEIE/EIE rearm, otherwise a stale ORE can re-pend IRQ. */
    if ((error & HAL_UART_ERROR_ORE) != 0U) __HAL_UART_CLEAR_OREFLAG(&huart6);
    tl_rs485_transport_uart_error(&rs485, error);
    if ((error & HAL_UART_ERROR_DMA) != 0U) tl_rs485_transport_dma_rx_transfer_error(&rs485);
    /* HAL has already ended/aborted DMA before delivering a blocking DMA RX
       error callback.  Starting another abort here races the HAL callback;
       publish recovery to the foreground instead. */
    dma_rx_running = false;
    dma_recovery_start_pending = true;
    tl_rs485_transport_rx_recovery_complete(&rs485, true);
}

void tl_rs485_stm32_uart_rx_abort_complete(void) {
    dma_rx_running = false;
    tl_rs485_transport_rx_recovery_complete(&rs485, true);
}

void tl_rs485_stm32_uart_tx_abort_complete(uint32_t now_us) {
    tl_rs485_transport_tx_aborted(&rs485, now_us);
}
