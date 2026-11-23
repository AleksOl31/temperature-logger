#ifndef TL_RS485_TRANSPORT_H
#define TL_RS485_TRANSPORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Fixed storage keeps the transport deterministic.  Four frames of 256 bytes
 * plus a 512-byte receive FIFO use 1.55 KiB before small bookkeeping fields. */
enum {
    TL_RS485_TX_QUEUE_DEPTH = 4U,
    TL_RS485_TX_MAX_BYTES = 256U,
    TL_RS485_RX_BUFFER_BYTES = 512U,
    TL_RS485_TX_ENABLE_SETTLE_US = 2U,
    TL_RS485_TX_TIMEOUT_SLACK_US = 2000U,
    TL_RS485_DEFAULT_BAUD = 115200U
};

typedef enum {
    TL_RS485_IDLE_RX = 0,
    TL_RS485_PREPARE_TX,
    TL_RS485_WAIT_TX_COMPLETE,
    TL_RS485_RETURN_TO_RX,
    TL_RS485_ERROR_RECOVERY
} TlRs485State;

typedef enum { TL_RS485_PORT_OK = 0, TL_RS485_PORT_BUSY, TL_RS485_PORT_ERROR } TlRs485PortStatus;

typedef struct {
    uint32_t tx_accepted, tx_completed, tx_failed, tx_queue_overflow;
    uint32_t rx_bytes, rx_buffer_overflow;
    uint32_t hal_tx_start_errors, hal_tx_start_busy, hal_rx_start_errors, hal_rx_start_busy;
    uint32_t uart_ore, uart_fe, uart_ne, uart_pe;
    uint32_t recovery_attempts, recovery_failures, direction_transitions, tx_timeouts;
    uint32_t dma_rx_start_attempts, dma_rx_start_failures, dma_rx_bytes_consumed;
    uint32_t dma_rx_ring_overrun, dma_rx_transfer_errors;
    uint32_t dma_rx_recovery_attempts, dma_rx_recovery_failures;
    uint32_t dma_rx_discarded_during_tx, dma_rx_restarts_after_tx;
} TlRs485Diagnostics;

typedef struct {
    void *context;
    void (*set_tx_direction)(void *context, bool transmit);
    TlRs485PortStatus (*start_tx)(void *context, const uint8_t *bytes, uint16_t length);
    TlRs485PortStatus (*start_rx)(void *context);
    TlRs485PortStatus (*abort_tx)(void *context);
} TlRs485Port;

typedef struct {
    uint8_t bytes[TL_RS485_TX_MAX_BYTES];
    uint16_t length;
} TlRs485TxFrame;

typedef struct {
    TlRs485Port port;
    TlRs485TxFrame tx[TL_RS485_TX_QUEUE_DEPTH];
    uint8_t rx[TL_RS485_RX_BUFFER_BYTES];
    uint16_t tx_head, tx_tail, tx_count;
    /* RX is a single-producer (IRQ), single-consumer (main loop) ring.  One
       slot is intentionally reserved to distinguish empty from full. */
    volatile uint16_t rx_head, rx_tail;
    uint32_t state_started_us, tx_started_us, baud;
    TlRs485State state;
    bool direction_tx, rx_start_needed, rx_recovery_pending, tx_abort_pending;
    volatile bool tx_complete_pending, tx_abort_complete_pending;
    volatile bool rx_recovery_complete_pending, rx_recovery_success, uart_error_pending;
    volatile uint32_t uart_error_mask_pending;
    TlRs485Diagnostics diagnostics;
} TlRs485Transport;

void tl_rs485_transport_init(TlRs485Transport *transport, const TlRs485Port *port,
                             uint32_t now_us, uint32_t baud);
/* 8N1 wire duration and timeout, rounded up to whole microseconds.  The
   fixed slack covers IRQ and main-loop latency without blocking either one. */
uint32_t tl_rs485_tx_wire_time_us(uint16_t length, uint32_t baud);
uint32_t tl_rs485_tx_timeout_us(uint16_t length, uint32_t baud);
bool tl_rs485_transport_enqueue(TlRs485Transport *transport, const uint8_t *bytes,
                                size_t length);
size_t tl_rs485_transport_read(TlRs485Transport *transport, uint8_t *bytes, size_t capacity);
void tl_rs485_transport_poll(TlRs485Transport *transport, uint32_t now_us);

/* These callbacks are driven by the HAL adapter.  Tx complete is called only
 * after the STM32F4 HAL observed USART TC, therefore the final stop bit has
 * left the UART before PB4 can be returned to receive. */
void tl_rs485_transport_tx_complete(TlRs485Transport *transport, uint32_t now_us);
void tl_rs485_transport_tx_aborted(TlRs485Transport *transport, uint32_t now_us);
void tl_rs485_transport_rx_byte(TlRs485Transport *transport, uint8_t byte);
void tl_rs485_transport_uart_error(TlRs485Transport *transport, uint32_t hal_error);
void tl_rs485_transport_rx_recovery_complete(TlRs485Transport *transport, bool success);
void tl_rs485_transport_dma_rx_bytes(TlRs485Transport *transport, uint32_t bytes);
void tl_rs485_transport_dma_rx_overrun(TlRs485Transport *transport, uint32_t bytes);
void tl_rs485_transport_dma_rx_discarded(TlRs485Transport *transport, uint32_t bytes);
void tl_rs485_transport_dma_rx_start(TlRs485Transport *transport, TlRs485PortStatus status);
void tl_rs485_transport_dma_rx_transfer_error(TlRs485Transport *transport);
void tl_rs485_transport_dma_rx_recovery(TlRs485Transport *transport, bool success);
void tl_rs485_transport_dma_rx_restarted_after_tx(TlRs485Transport *transport);

const TlRs485Diagnostics *tl_rs485_transport_diagnostics(const TlRs485Transport *transport);
TlRs485State tl_rs485_transport_state(const TlRs485Transport *transport);
bool tl_rs485_transport_tx_active(const TlRs485Transport *transport);

#endif
