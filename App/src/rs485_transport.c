#include "rs485_transport.h"

#include <string.h>

enum { TL_HAL_UART_ERROR_PE = 0x00000001U, TL_HAL_UART_ERROR_NE = 0x00000002U,
       TL_HAL_UART_ERROR_FE = 0x00000004U, TL_HAL_UART_ERROR_ORE = 0x00000008U };

uint32_t tl_rs485_tx_wire_time_us(uint16_t length, uint32_t baud) {
    uint64_t numerator;
    if (baud == 0U) return UINT32_MAX;
    /* 8N1 is ten line bits.  Division rounds up: the timeout must never be
       shorter than the final stop bit because of integer truncation. */
    numerator = (uint64_t)length * 10U * 1000000U;
    return numerator > ((uint64_t)UINT32_MAX * baud) ? UINT32_MAX :
           (uint32_t)((numerator + baud - 1U) / baud);
}

uint32_t tl_rs485_tx_timeout_us(uint16_t length, uint32_t baud) {
    uint32_t wire_time_us = tl_rs485_tx_wire_time_us(length, baud);
    if (wire_time_us > UINT32_MAX - TL_RS485_TX_TIMEOUT_SLACK_US) return UINT32_MAX;
    return wire_time_us + TL_RS485_TX_TIMEOUT_SLACK_US;
}

static void direction(TlRs485Transport *t, bool transmit) {
    if (t->direction_tx == transmit) return;
    t->direction_tx = transmit;
    ++t->diagnostics.direction_transitions;
    if (t->port.set_tx_direction != NULL) t->port.set_tx_direction(t->port.context, transmit);
}

static void discard_active(TlRs485Transport *t) {
    if (t->tx_count == 0U) return;
    t->tx_head = (uint16_t)((t->tx_head + 1U) % TL_RS485_TX_QUEUE_DEPTH);
    --t->tx_count;
}

static void request_rx(TlRs485Transport *t) { t->rx_start_needed = true; }

void tl_rs485_transport_init(TlRs485Transport *t, const TlRs485Port *port, uint32_t now_us,
                             uint32_t baud) {
    if (t == NULL) return;
    memset(t, 0, sizeof(*t));
    if (port != NULL) t->port = *port;
    t->baud = baud == 0U ? TL_RS485_DEFAULT_BAUD : baud;
    t->state = TL_RS485_IDLE_RX;
    t->state_started_us = now_us;
    t->rx_start_needed = true;
    /* The physical default is receive: PB4 LOW disables DE and enables /RE
       when the MAX3485 pins are tied together. */
    if (t->port.set_tx_direction != NULL) t->port.set_tx_direction(t->port.context, false);
}

bool tl_rs485_transport_enqueue(TlRs485Transport *t, const uint8_t *bytes, size_t length) {
    TlRs485TxFrame *frame;
    if (t == NULL || bytes == NULL || length == 0U || length > TL_RS485_TX_MAX_BYTES) return false;
    if (t->tx_count == TL_RS485_TX_QUEUE_DEPTH) { ++t->diagnostics.tx_queue_overflow; return false; }
    frame = &t->tx[t->tx_tail];
    memcpy(frame->bytes, bytes, length);
    frame->length = (uint16_t)length;
    t->tx_tail = (uint16_t)((t->tx_tail + 1U) % TL_RS485_TX_QUEUE_DEPTH);
    ++t->tx_count;
    ++t->diagnostics.tx_accepted;
    return true;
}

size_t tl_rs485_transport_read(TlRs485Transport *t, uint8_t *bytes, size_t capacity) {
    size_t copied = 0U;
    if (t == NULL || bytes == NULL) return 0U;
    while (copied < capacity && t->rx_head != t->rx_tail) {
        bytes[copied++] = t->rx[t->rx_head];
        t->rx_head = (uint16_t)((t->rx_head + 1U) % TL_RS485_RX_BUFFER_BYTES);
    }
    return copied;
}

void tl_rs485_transport_poll(TlRs485Transport *t, uint32_t now_us) {
    TlRs485PortStatus result;
    TlRs485TxFrame *frame;
    if (t == NULL) return;

    /* UART IRQ only publishes completion/error flags.  Queue ownership stays
       in main-loop, avoiding a tx_count read-modify-write race with enqueue. */
    if (t->tx_complete_pending) {
        t->tx_complete_pending = false;
        if (t->state == TL_RS485_WAIT_TX_COMPLETE) {
            discard_active(t);
            ++t->diagnostics.tx_completed;
            t->state = TL_RS485_RETURN_TO_RX;
            t->state_started_us = now_us;
        }
    }
    if (t->tx_abort_complete_pending) {
        t->tx_abort_complete_pending = false;
        if (t->tx_abort_pending) {
            t->tx_abort_pending = false;
            discard_active(t);
            t->state = TL_RS485_RETURN_TO_RX;
            t->state_started_us = now_us;
        }
    }
    if (t->uart_error_pending) {
        uint32_t error = t->uart_error_mask_pending;
        t->uart_error_pending = false;
        t->uart_error_mask_pending = 0U;
        if ((error & TL_HAL_UART_ERROR_ORE) != 0U) ++t->diagnostics.uart_ore;
        if ((error & TL_HAL_UART_ERROR_FE) != 0U) ++t->diagnostics.uart_fe;
        if ((error & TL_HAL_UART_ERROR_NE) != 0U) ++t->diagnostics.uart_ne;
        if ((error & TL_HAL_UART_ERROR_PE) != 0U) ++t->diagnostics.uart_pe;
        ++t->diagnostics.recovery_attempts;
        t->rx_recovery_pending = true;
        if (t->state == TL_RS485_IDLE_RX) t->state = TL_RS485_ERROR_RECOVERY;
    }
    if (t->rx_recovery_complete_pending) {
        bool success = t->rx_recovery_success;
        t->rx_recovery_complete_pending = false;
        t->rx_recovery_pending = false;
        if (!success) ++t->diagnostics.recovery_failures;
        request_rx(t);
        if (t->state == TL_RS485_ERROR_RECOVERY) t->state = TL_RS485_IDLE_RX;
    }

    if (t->state == TL_RS485_WAIT_TX_COMPLETE && !t->tx_abort_pending &&
        (uint32_t)(now_us - t->tx_started_us) >=
            tl_rs485_tx_timeout_us(t->tx[t->tx_head].length, t->baud)) {
        ++t->diagnostics.tx_timeouts;
        ++t->diagnostics.tx_failed;
        t->tx_abort_pending = true;
        result = t->port.abort_tx == NULL ? TL_RS485_PORT_ERROR : t->port.abort_tx(t->port.context);
        if (result == TL_RS485_PORT_ERROR) {
            ++t->diagnostics.recovery_failures;
            discard_active(t);
            t->tx_abort_pending = false;
            t->state = TL_RS485_RETURN_TO_RX;
        }
        return;
    }

    if (t->state == TL_RS485_RETURN_TO_RX) {
        direction(t, false);
        t->state = t->rx_recovery_pending ? TL_RS485_ERROR_RECOVERY : TL_RS485_IDLE_RX;
        t->state_started_us = now_us;
        request_rx(t);
    }

    if (!t->rx_recovery_pending && t->rx_start_needed && !t->direction_tx) {
        result = t->port.start_rx == NULL ? TL_RS485_PORT_ERROR : t->port.start_rx(t->port.context);
        if (result == TL_RS485_PORT_OK) t->rx_start_needed = false;
        else if (result == TL_RS485_PORT_BUSY) ++t->diagnostics.hal_rx_start_busy;
        else { ++t->diagnostics.hal_rx_start_errors; ++t->diagnostics.recovery_failures; }
    }

    if (t->state == TL_RS485_ERROR_RECOVERY || t->rx_recovery_pending) return;
    if (t->state == TL_RS485_IDLE_RX) {
        if (t->tx_count == 0U) return;
        direction(t, true);
        t->state = TL_RS485_PREPARE_TX;
        t->state_started_us = now_us;
        return;
    }
    if (t->state != TL_RS485_PREPARE_TX ||
        (uint32_t)(now_us - t->state_started_us) < TL_RS485_TX_ENABLE_SETTLE_US) return;
    frame = &t->tx[t->tx_head];
    result = t->port.start_tx == NULL ? TL_RS485_PORT_ERROR :
             t->port.start_tx(t->port.context, frame->bytes, frame->length);
    if (result == TL_RS485_PORT_OK) { t->state = TL_RS485_WAIT_TX_COMPLETE; t->tx_started_us = now_us; }
    else if (result == TL_RS485_PORT_BUSY) ++t->diagnostics.hal_tx_start_busy;
    else { ++t->diagnostics.hal_tx_start_errors; ++t->diagnostics.tx_failed; discard_active(t); t->state = TL_RS485_RETURN_TO_RX; }
}

void tl_rs485_transport_tx_complete(TlRs485Transport *t, uint32_t now_us) {
    (void)now_us;
    if (t != NULL) t->tx_complete_pending = true;
}

void tl_rs485_transport_tx_aborted(TlRs485Transport *t, uint32_t now_us) {
    (void)now_us;
    if (t != NULL) t->tx_abort_complete_pending = true;
}

void tl_rs485_transport_rx_byte(TlRs485Transport *t, uint8_t byte) {
    uint16_t next;
    if (t == NULL) return;
    ++t->diagnostics.rx_bytes;
    next = (uint16_t)((t->rx_tail + 1U) % TL_RS485_RX_BUFFER_BYTES);
    if (next == t->rx_head) {
        ++t->diagnostics.rx_buffer_overflow;
        /* Losing one byte must not stop the interrupt-driven receiver. */
        request_rx(t);
        return;
    }
    t->rx[t->rx_tail] = byte;
    t->rx_tail = next;
    request_rx(t);
}

void tl_rs485_transport_uart_error(TlRs485Transport *t, uint32_t error) {
    if (t == NULL) return;
    t->uart_error_mask_pending |= error;
    t->uart_error_pending = true;
}

void tl_rs485_transport_rx_recovery_complete(TlRs485Transport *t, bool success) {
    if (t == NULL) return;
    t->rx_recovery_success = success;
    t->rx_recovery_complete_pending = true;
}

void tl_rs485_transport_dma_rx_bytes(TlRs485Transport *t, uint32_t bytes) {
    if (t != NULL) t->diagnostics.dma_rx_bytes_consumed += bytes;
}
void tl_rs485_transport_dma_rx_overrun(TlRs485Transport *t, uint32_t bytes) {
    if (t != NULL) t->diagnostics.dma_rx_ring_overrun += bytes;
}
void tl_rs485_transport_dma_rx_discarded(TlRs485Transport *t, uint32_t bytes) {
    if (t != NULL) t->diagnostics.dma_rx_discarded_during_tx += bytes;
}
void tl_rs485_transport_dma_rx_start(TlRs485Transport *t, TlRs485PortStatus status) {
    if (t == NULL) return;
    ++t->diagnostics.dma_rx_start_attempts;
    if (status != TL_RS485_PORT_OK) ++t->diagnostics.dma_rx_start_failures;
}
void tl_rs485_transport_dma_rx_transfer_error(TlRs485Transport *t) {
    if (t != NULL) ++t->diagnostics.dma_rx_transfer_errors;
}
void tl_rs485_transport_dma_rx_recovery(TlRs485Transport *t, bool success) {
    if (t == NULL) return;
    ++t->diagnostics.dma_rx_recovery_attempts;
    if (!success) ++t->diagnostics.dma_rx_recovery_failures;
}
void tl_rs485_transport_dma_rx_restarted_after_tx(TlRs485Transport *t) {
    if (t != NULL) ++t->diagnostics.dma_rx_restarts_after_tx;
}

const TlRs485Diagnostics *tl_rs485_transport_diagnostics(const TlRs485Transport *t) {
    return t == NULL ? NULL : &t->diagnostics;
}
TlRs485State tl_rs485_transport_state(const TlRs485Transport *t) {
    return t == NULL ? TL_RS485_ERROR_RECOVERY : t->state;
}
bool tl_rs485_transport_tx_active(const TlRs485Transport *t) {
    return t != NULL && (t->state == TL_RS485_PREPARE_TX || t->state == TL_RS485_WAIT_TX_COMPLETE ||
                          t->state == TL_RS485_RETURN_TO_RX || t->tx_abort_pending);
}
