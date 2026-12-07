#ifndef TL_GALILEOSKY_DELIVERY_H
#define TL_GALILEOSKY_DELIVERY_H

#include "galileosky_telemetry_encoder.h"
#include "rs485_transport.h"

#include <stdbool.h>
#include <stdint.h>

/* A deliberately small bounded queue.  Packets are measurements, not an
 * unbounded historical log: when it is full the newly completed cycle is
 * rejected and accounted for. */
enum {
    TL_GALILEOSKY_DELIVERY_QUEUE_DEPTH = 2U,
    TL_GALILEOSKY_ACK_BYTES = 3U,
    TL_GALILEOSKY_ACK_TIMEOUT_MS = 5000U,
    /* Two complete ACK windows avoid calling a single delayed packet a loss. */
    TL_GALILEOSKY_ACK_CONFIRMATION_FRESH_MS = 10000U
};

typedef enum {
    TL_GALILEOSKY_DELIVERY_IDLE = 0,
    TL_GALILEOSKY_DELIVERY_WAIT_TX_COMPLETE,
    TL_GALILEOSKY_DELIVERY_WAIT_ACK
} TlGalileoskyDeliveryState;

typedef enum {
    TL_GALILEOSKY_LINK_TX_DISABLED = 0,
    TL_GALILEOSKY_LINK_WAITING_CONFIRMATION,
    TL_GALILEOSKY_LINK_CONFIRMED,
    TL_GALILEOSKY_LINK_NO_CONFIRMATION
} TlGalileoskyDeliveryLinkState;

typedef struct {
    TlGalileoskyDeliveryLinkState state;
    uint32_t ack_received;
    uint32_t ack_timeout;
    uint32_t last_ack_ms;
    bool has_valid_ack;
} TlGalileoskyDeliveryLinkStatus;

typedef struct {
    uint8_t bytes[TL_GALILEOSKY_TELEMETRY_MAX_PACKET_SIZE];
    uint16_t length;
    uint16_t crc16;
    uint32_t cycle_id;
} TlGalileoskyQueuedPacket;

typedef struct {
    uint32_t packets_built;
    uint32_t packets_rejected_untrusted_utc;
    uint32_t packets_rejected_no_valid_samples;
    uint32_t packets_queued;
    uint32_t packets_sent;
    uint32_t tx_start_failed;
    uint32_t tx_completed;
    uint32_t ack_received;
    uint32_t ack_timeout;
    uint32_t invalid_ack;
    uint32_t queue_overflow;
    uint32_t packets_dropped;
    uint32_t rx_bytes_ignored;
    uint32_t last_ack_ms;
    bool has_valid_ack;
} TlGalileoskyDeliveryDiagnostics;

typedef struct {
    TlRs485Transport *transport;
    TlGalileoskyQueuedPacket queue[TL_GALILEOSKY_DELIVERY_QUEUE_DEPTH];
    uint8_t queue_head;
    uint8_t queue_tail;
    uint8_t queue_count;
    uint8_t ack[TL_GALILEOSKY_ACK_BYTES];
    uint8_t ack_used;
    uint32_t observed_tx_completed;
    uint32_t observed_tx_failed;
    uint32_t ack_deadline_ms;
    TlGalileoskyDeliveryState state;
    TlGalileoskyDeliveryDiagnostics diagnostics;
} TlGalileoskyDelivery;

void tl_galileosky_delivery_init(TlGalileoskyDelivery *delivery,
                                 TlRs485Transport *transport);

/* Builds an immutable packet from exactly one completed measurement cycle.
 * A packet admitted while UTC was trusted remains immutable if RTC trust
 * changes later; no current-clock value is substituted at send time. */
TlGalileoskyTelemetryEncodeStatus tl_galileosky_delivery_submit(
    TlGalileoskyDelivery *delivery,
    const TlTelemetrySnapshot *snapshot,
    const TlMeasurementCycleMetadata *measurement,
    const char *imei);

/* Non-blocking foreground service.  The underlying Stage 4A transport owns
 * DE//RE timing and copies each submitted frame into its own queue. */
void tl_galileosky_delivery_poll(TlGalileoskyDelivery *delivery,
                                 uint32_t now_ms);

const TlGalileoskyDeliveryDiagnostics *tl_galileosky_delivery_diagnostics(
    const TlGalileoskyDelivery *delivery);
TlGalileoskyDeliveryState tl_galileosky_delivery_state(
    const TlGalileoskyDelivery *delivery);
/* A presentation view of the existing ACK tracker.  It does not send, retry,
 * or acknowledge packets and therefore cannot change transport behavior. */
TlGalileoskyDeliveryLinkStatus tl_galileosky_delivery_link_status(
    const TlGalileoskyDelivery *delivery, bool transmission_enabled,
    uint32_t now_ms);

#endif /* TL_GALILEOSKY_DELIVERY_H */
