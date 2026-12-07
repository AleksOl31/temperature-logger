#include "galileosky_delivery.h"

#include <string.h>

enum { TL_GALILEOSKY_ACK_HEADER = 0x02U };

static bool deadline_reached(uint32_t now_ms, uint32_t deadline_ms) {
    return (uint32_t)(now_ms - deadline_ms) < UINT32_C(0x80000000);
}

static TlGalileoskyQueuedPacket *active(TlGalileoskyDelivery *delivery) {
    return delivery->queue_count == 0U ? NULL : &delivery->queue[delivery->queue_head];
}

static void discard_active(TlGalileoskyDelivery *delivery) {
    if (delivery->queue_count == 0U) return;
    delivery->queue_head = (uint8_t)((delivery->queue_head + 1U) %
                                     TL_GALILEOSKY_DELIVERY_QUEUE_DEPTH);
    --delivery->queue_count;
    delivery->ack_used = 0U;
    delivery->state = TL_GALILEOSKY_DELIVERY_IDLE;
}

static void consume_rx(TlGalileoskyDelivery *delivery, uint32_t now_ms) {
    uint8_t bytes[32];
    size_t count;

    do {
        count = tl_rs485_transport_read(delivery->transport, bytes, sizeof(bytes));
        for (size_t index = 0U; index < count; ++index) {
            uint8_t byte = bytes[index];
            if (delivery->state != TL_GALILEOSKY_DELIVERY_WAIT_ACK) {
                ++delivery->diagnostics.rx_bytes_ignored;
                continue;
            }
            if (delivery->ack_used == 0U && byte != TL_GALILEOSKY_ACK_HEADER) {
                ++delivery->diagnostics.rx_bytes_ignored;
                continue;
            }
            delivery->ack[delivery->ack_used++] = byte;
            if (delivery->ack_used != TL_GALILEOSKY_ACK_BYTES) continue;
            {
                TlGalileoskyQueuedPacket *packet = active(delivery);
                uint16_t received_crc = (uint16_t)delivery->ack[1] |
                                        (uint16_t)((uint16_t)delivery->ack[2] << 8U);
                if (packet != NULL && received_crc == packet->crc16) {
                    ++delivery->diagnostics.ack_received;
                    delivery->diagnostics.last_ack_ms = now_ms;
                    delivery->diagnostics.has_valid_ack = true;
                    discard_active(delivery);
                } else {
                    ++delivery->diagnostics.invalid_ack;
                    delivery->ack_used = 0U;
                }
            }
        }
    } while (count == sizeof(bytes));
}

void tl_galileosky_delivery_init(TlGalileoskyDelivery *delivery,
                                 TlRs485Transport *transport) {
    if (delivery == NULL) return;
    memset(delivery, 0, sizeof(*delivery));
    delivery->transport = transport;
}

TlGalileoskyTelemetryEncodeStatus tl_galileosky_delivery_submit(
    TlGalileoskyDelivery *delivery,
    const TlTelemetrySnapshot *snapshot,
    const TlMeasurementCycleMetadata *measurement,
    const char *imei) {
    TlGalileoskyTelemetryInput input;
    TlGalileoskyQueuedPacket *packet;
    size_t length = 0U;
    TlGalileoskyTelemetryEncodeStatus status;

    if (delivery == NULL || delivery->transport == NULL) {
        return TL_GALILEOSKY_TELEMETRY_INVALID_ARGUMENT;
    }
    if (delivery->queue_count == TL_GALILEOSKY_DELIVERY_QUEUE_DEPTH) {
        ++delivery->diagnostics.queue_overflow;
        ++delivery->diagnostics.packets_dropped;
        return TL_GALILEOSKY_TELEMETRY_INSUFFICIENT_BUFFER;
    }
    packet = &delivery->queue[delivery->queue_tail];
    input.snapshot = snapshot;
    input.measurement = measurement;
    input.imei = imei;
    status = tl_galileosky_telemetry_build(&input, packet->bytes,
                                           sizeof(packet->bytes), &length);
    if (status != TL_GALILEOSKY_TELEMETRY_OK) {
        if (status == TL_GALILEOSKY_TELEMETRY_UNTRUSTED_TIME ||
            status == TL_GALILEOSKY_TELEMETRY_INVALID_CYCLE) {
            ++delivery->diagnostics.packets_rejected_untrusted_utc;
        } else if (status == TL_GALILEOSKY_TELEMETRY_NO_MEASUREMENTS) {
            ++delivery->diagnostics.packets_rejected_no_valid_samples;
        } else {
            ++delivery->diagnostics.packets_dropped;
        }
        return status;
    }
    packet->length = (uint16_t)length;
    packet->crc16 = (uint16_t)packet->bytes[length - 2U] |
                    (uint16_t)((uint16_t)packet->bytes[length - 1U] << 8U);
    packet->cycle_id = measurement->cycle_id;
    delivery->queue_tail = (uint8_t)((delivery->queue_tail + 1U) %
                                     TL_GALILEOSKY_DELIVERY_QUEUE_DEPTH);
    ++delivery->queue_count;
    ++delivery->diagnostics.packets_built;
    ++delivery->diagnostics.packets_queued;
    return TL_GALILEOSKY_TELEMETRY_OK;
}

void tl_galileosky_delivery_poll(TlGalileoskyDelivery *delivery,
                                 uint32_t now_ms) {
    const TlRs485Diagnostics *transport_diagnostics;
    TlGalileoskyQueuedPacket *packet;

    if (delivery == NULL || delivery->transport == NULL) return;
    transport_diagnostics = tl_rs485_transport_diagnostics(delivery->transport);
    if (transport_diagnostics == NULL) return;

    if (delivery->state == TL_GALILEOSKY_DELIVERY_WAIT_TX_COMPLETE) {
        if (transport_diagnostics->tx_failed != delivery->observed_tx_failed) {
            delivery->observed_tx_failed = transport_diagnostics->tx_failed;
            ++delivery->diagnostics.tx_start_failed;
            ++delivery->diagnostics.packets_dropped;
            discard_active(delivery);
        } else if (transport_diagnostics->tx_completed != delivery->observed_tx_completed) {
            delivery->observed_tx_completed = transport_diagnostics->tx_completed;
            ++delivery->diagnostics.tx_completed;
            delivery->ack_deadline_ms = now_ms + TL_GALILEOSKY_ACK_TIMEOUT_MS;
            delivery->ack_used = 0U;
            delivery->state = TL_GALILEOSKY_DELIVERY_WAIT_ACK;
        }
    }

    consume_rx(delivery, now_ms);
    if (delivery->state == TL_GALILEOSKY_DELIVERY_WAIT_ACK &&
        deadline_reached(now_ms, delivery->ack_deadline_ms)) {
        ++delivery->diagnostics.ack_timeout;
        ++delivery->diagnostics.packets_dropped;
        discard_active(delivery);
    }

    if (delivery->state != TL_GALILEOSKY_DELIVERY_IDLE) return;
    packet = active(delivery);
    if (packet == NULL) return;
    delivery->observed_tx_completed = transport_diagnostics->tx_completed;
    delivery->observed_tx_failed = transport_diagnostics->tx_failed;
    if (!tl_rs485_transport_enqueue(delivery->transport, packet->bytes, packet->length)) {
        ++delivery->diagnostics.tx_start_failed;
        ++delivery->diagnostics.packets_dropped;
        discard_active(delivery);
        return;
    }
    ++delivery->diagnostics.packets_sent;
    delivery->state = TL_GALILEOSKY_DELIVERY_WAIT_TX_COMPLETE;
}

const TlGalileoskyDeliveryDiagnostics *tl_galileosky_delivery_diagnostics(
    const TlGalileoskyDelivery *delivery) {
    return delivery == NULL ? NULL : &delivery->diagnostics;
}

TlGalileoskyDeliveryState tl_galileosky_delivery_state(
    const TlGalileoskyDelivery *delivery) {
    return delivery == NULL ? TL_GALILEOSKY_DELIVERY_IDLE : delivery->state;
}

TlGalileoskyDeliveryLinkStatus tl_galileosky_delivery_link_status(
    const TlGalileoskyDelivery *delivery, bool transmission_enabled,
    uint32_t now_ms) {
    TlGalileoskyDeliveryLinkStatus status = {0};
    const TlGalileoskyDeliveryDiagnostics *diagnostics;

    if (!transmission_enabled || delivery == NULL) {
        status.state = TL_GALILEOSKY_LINK_TX_DISABLED;
        return status;
    }
    diagnostics = &delivery->diagnostics;
    status.ack_received = diagnostics->ack_received;
    status.ack_timeout = diagnostics->ack_timeout;
    status.last_ack_ms = diagnostics->last_ack_ms;
    status.has_valid_ack = diagnostics->has_valid_ack;
    if (!status.has_valid_ack) {
        status.state = TL_GALILEOSKY_LINK_WAITING_CONFIRMATION;
    } else if ((uint32_t)(now_ms - status.last_ack_ms) <
               TL_GALILEOSKY_ACK_CONFIRMATION_FRESH_MS) {
        status.state = TL_GALILEOSKY_LINK_CONFIRMED;
    } else {
        status.state = TL_GALILEOSKY_LINK_NO_CONFIRMATION;
    }
    return status;
}
