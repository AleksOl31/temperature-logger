#include "galileosky_delivery.h"

#include <assert.h>
#include <string.h>

typedef struct {
    TlRs485PortStatus start_tx_status;
    bool direction_tx;
    uint32_t direction_changes;
    uint32_t start_tx_calls;
    uint8_t transmitted[TL_RS485_TX_MAX_BYTES];
    uint16_t transmitted_length;
} FakePort;

static void set_direction(void *context, bool transmit) {
    FakePort *port = context;
    if (port->direction_tx != transmit) ++port->direction_changes;
    port->direction_tx = transmit;
}

static TlRs485PortStatus start_tx(void *context, const uint8_t *bytes, uint16_t length) {
    FakePort *port = context;
    ++port->start_tx_calls;
    port->transmitted_length = length;
    memcpy(port->transmitted, bytes, length);
    return port->start_tx_status;
}

static TlRs485PortStatus start_rx(void *context) {
    (void)context;
    return TL_RS485_PORT_OK;
}

static TlRs485PortStatus abort_tx(void *context) {
    (void)context;
    return TL_RS485_PORT_OK;
}

static void init_transport(TlRs485Transport *transport, FakePort *fake) {
    const TlRs485Port port = { fake, set_direction, start_tx, start_rx, abort_tx };
    memset(fake, 0, sizeof(*fake));
    fake->start_tx_status = TL_RS485_PORT_OK;
    tl_rs485_transport_init(transport, &port, 0U, TL_RS485_DEFAULT_BAUD);
    tl_rs485_transport_poll(transport, 0U);
}

static TlMeasurementCycleMetadata trusted_metadata(uint32_t cycle_id, uint32_t timestamp) {
    TlMeasurementCycleMetadata metadata;
    memset(&metadata, 0, sizeof(metadata));
    metadata.cycle_id = cycle_id;
    metadata.cycle_reference_ms = 777U;
    metadata.utc_seconds = timestamp;
    metadata.utc_anchor_generation = 9U;
    metadata.trust_state = TL_RTC_TRUST_TRUSTED;
    metadata.utc_valid = true;
    metadata.utc_trusted = true;
    metadata.ready = true;
    return metadata;
}

static TlTelemetrySnapshot snapshot_for(const TlMeasurementCycleMetadata *metadata,
                                        uint8_t valid_channels) {
    TlTelemetrySnapshot snapshot;
    memset(&snapshot, 0, sizeof(snapshot));
    snapshot.format_version = TL_TELEMETRY_SNAPSHOT_VERSION;
    snapshot.channel_count = TL_LOGICAL_CHANNEL_COUNT;
    for (uint8_t index = 0U; index < valid_channels; ++index) {
        TlTelemetryChannel *channel = &snapshot.channels[index];
        channel->logical_index = index;
        channel->enabled = true;
        channel->bound = true;
        channel->present = true;
        channel->valid = true;
        channel->fresh = true;
        channel->temperature_x100 = (int16_t)(2550 + index);
        channel->measurement_timestamp_ms = metadata->cycle_reference_ms;
    }
    for (uint8_t index = valid_channels; index < TL_LOGICAL_CHANNEL_COUNT; ++index) {
        snapshot.channels[index].logical_index = index;
    }
    return snapshot;
}

static void begin_and_complete_tx(TlGalileoskyDelivery *delivery,
                                  TlRs485Transport *transport,
                                  uint32_t now_ms) {
    tl_galileosky_delivery_poll(delivery, now_ms);
    tl_rs485_transport_poll(transport, now_ms);
    tl_rs485_transport_poll(transport, now_ms + TL_RS485_TX_ENABLE_SETTLE_US);
    tl_rs485_transport_tx_complete(transport, now_ms + 3U);
    tl_rs485_transport_poll(transport, now_ms + 3U);
    tl_galileosky_delivery_poll(delivery, now_ms + 3U);
    assert(tl_galileosky_delivery_state(delivery) == TL_GALILEOSKY_DELIVERY_WAIT_ACK);
}

static void feed_ack(TlGalileoskyDelivery *delivery, TlRs485Transport *transport,
                     uint16_t crc, uint32_t now_ms) {
    tl_rs485_transport_rx_byte(transport, 0x02U);
    tl_rs485_transport_rx_byte(transport, (uint8_t)(crc & 0xFFU));
    tl_rs485_transport_rx_byte(transport, (uint8_t)(crc >> 8U));
    tl_galileosky_delivery_poll(delivery, now_ms);
}

static uint32_t packet_timestamp(const uint8_t *packet) {
    return (uint32_t)packet[20] | ((uint32_t)packet[21] << 8U) |
           ((uint32_t)packet[22] << 16U) | ((uint32_t)packet[23] << 24U);
}

static void test_full_cycle_packet_ack_and_immutable_buffer(void) {
    TlRs485Transport transport;
    TlGalileoskyDelivery delivery;
    TlMeasurementCycleMetadata metadata = trusted_metadata(1U, 1796038911U);
    TlTelemetrySnapshot snapshot = snapshot_for(&metadata, TL_LOGICAL_CHANNEL_COUNT);
    FakePort fake;
    uint16_t crc;

    init_transport(&transport, &fake);
    tl_galileosky_delivery_init(&delivery, &transport);
    assert(tl_galileosky_delivery_submit(&delivery, &snapshot, &metadata,
                                         "665478817306164") == TL_GALILEOSKY_TELEMETRY_OK);
    assert(tl_galileosky_delivery_diagnostics(&delivery)->packets_built == 1U);
    begin_and_complete_tx(&delivery, &transport, 10U);
    assert(fake.transmitted_length == 89U);
    assert(packet_timestamp(fake.transmitted) == metadata.utc_seconds);
    snapshot.channels[0].temperature_x100 = -1234;
    assert(fake.transmitted[29] == 0xF6U && fake.transmitted[30] == 0x09U);
    crc = (uint16_t)fake.transmitted[fake.transmitted_length - 2U] |
          (uint16_t)((uint16_t)fake.transmitted[fake.transmitted_length - 1U] << 8U);
    feed_ack(&delivery, &transport, crc, 14U);
    assert(tl_galileosky_delivery_state(&delivery) == TL_GALILEOSKY_DELIVERY_IDLE);
    assert(tl_galileosky_delivery_diagnostics(&delivery)->tx_completed == 1U);
    assert(tl_galileosky_delivery_diagnostics(&delivery)->ack_received == 1U);
    assert(!fake.direction_tx);
}

static void test_rejections_queue_and_failure(void) {
    TlRs485Transport transport;
    TlGalileoskyDelivery delivery;
    TlMeasurementCycleMetadata metadata = trusted_metadata(2U, 1796038911U);
    TlTelemetrySnapshot snapshot = snapshot_for(&metadata, 1U);
    FakePort fake;

    init_transport(&transport, &fake);
    tl_galileosky_delivery_init(&delivery, &transport);
    metadata.utc_trusted = false;
    assert(tl_galileosky_delivery_submit(&delivery, &snapshot, &metadata,
                                         "665478817306164") == TL_GALILEOSKY_TELEMETRY_UNTRUSTED_TIME);
    assert(tl_galileosky_delivery_diagnostics(&delivery)->packets_rejected_untrusted_utc == 1U);
    metadata = trusted_metadata(2U, 1796038911U);
    snapshot.channels[0].valid = false;
    assert(tl_galileosky_delivery_submit(&delivery, &snapshot, &metadata,
                                         "665478817306164") == TL_GALILEOSKY_TELEMETRY_NO_MEASUREMENTS);
    snapshot = snapshot_for(&metadata, 1U);
    assert(tl_galileosky_delivery_submit(&delivery, &snapshot, &metadata,
                                         "665478817306164") == TL_GALILEOSKY_TELEMETRY_OK);
    assert(tl_galileosky_delivery_submit(&delivery, &snapshot, &metadata,
                                         "665478817306164") == TL_GALILEOSKY_TELEMETRY_OK);
    assert(tl_galileosky_delivery_submit(&delivery, &snapshot, &metadata,
                                         "665478817306164") == TL_GALILEOSKY_TELEMETRY_INSUFFICIENT_BUFFER);
    assert(tl_galileosky_delivery_diagnostics(&delivery)->queue_overflow == 1U);

    tl_galileosky_delivery_poll(&delivery, 0U);
    fake.start_tx_status = TL_RS485_PORT_ERROR;
    tl_rs485_transport_poll(&transport, 0U);
    tl_rs485_transport_poll(&transport, TL_RS485_TX_ENABLE_SETTLE_US);
    tl_rs485_transport_poll(&transport, 3U);
    tl_galileosky_delivery_poll(&delivery, 3U);
    assert(tl_galileosky_delivery_diagnostics(&delivery)->tx_start_failed == 1U);
    assert(tl_galileosky_delivery_diagnostics(&delivery)->packets_dropped >= 2U);
}

static void test_invalid_ack_timeout_and_wrap(void) {
    TlRs485Transport transport;
    TlGalileoskyDelivery delivery;
    TlMeasurementCycleMetadata metadata = trusted_metadata(3U, 1796038911U);
    TlTelemetrySnapshot snapshot = snapshot_for(&metadata, 1U);
    FakePort fake;

    init_transport(&transport, &fake);
    tl_galileosky_delivery_init(&delivery, &transport);
    assert(tl_galileosky_delivery_submit(&delivery, &snapshot, &metadata,
                                         "665478817306164") == TL_GALILEOSKY_TELEMETRY_OK);
    begin_and_complete_tx(&delivery, &transport, UINT32_MAX - 10U);
    feed_ack(&delivery, &transport, 0x1234U, UINT32_MAX - 5U);
    assert(tl_galileosky_delivery_diagnostics(&delivery)->invalid_ack == 1U);
    tl_galileosky_delivery_poll(&delivery, 4991U);
    assert(tl_galileosky_delivery_diagnostics(&delivery)->ack_timeout == 0U);
    tl_galileosky_delivery_poll(&delivery, 4992U);
    assert(tl_galileosky_delivery_diagnostics(&delivery)->ack_timeout == 1U);
    assert(tl_galileosky_delivery_state(&delivery) == TL_GALILEOSKY_DELIVERY_IDLE);
}

static void test_link_status_uses_existing_ack_tracker(void) {
    TlRs485Transport transport;
    TlGalileoskyDelivery delivery;
    TlMeasurementCycleMetadata metadata = trusted_metadata(4U, 1796038911U);
    TlTelemetrySnapshot snapshot = snapshot_for(&metadata, 1U);
    TlGalileoskyDeliveryLinkStatus status;
    FakePort fake;
    uint16_t crc;

    init_transport(&transport, &fake);
    tl_galileosky_delivery_init(&delivery, &transport);
    status = tl_galileosky_delivery_link_status(&delivery, false, 0U);
    assert(status.state == TL_GALILEOSKY_LINK_TX_DISABLED);
    status = tl_galileosky_delivery_link_status(&delivery, true, 0U);
    assert(status.state == TL_GALILEOSKY_LINK_WAITING_CONFIRMATION);
    assert(tl_galileosky_delivery_submit(&delivery, &snapshot, &metadata,
                                         "665478817306164") == TL_GALILEOSKY_TELEMETRY_OK);
    begin_and_complete_tx(&delivery, &transport, 10U);
    crc = (uint16_t)fake.transmitted[fake.transmitted_length - 2U] |
          (uint16_t)((uint16_t)fake.transmitted[fake.transmitted_length - 1U] << 8U);
    feed_ack(&delivery, &transport, crc, 14U);
    status = tl_galileosky_delivery_link_status(&delivery, true, 14U);
    assert(status.state == TL_GALILEOSKY_LINK_CONFIRMED && status.has_valid_ack &&
           status.ack_received == 1U && status.last_ack_ms == 14U);
    status = tl_galileosky_delivery_link_status(
        &delivery, true, 14U + TL_GALILEOSKY_ACK_CONFIRMATION_FRESH_MS);
    assert(status.state == TL_GALILEOSKY_LINK_NO_CONFIRMATION);
}

int main(void) {
    test_full_cycle_packet_ack_and_immutable_buffer();
    test_rejections_queue_and_failure();
    test_invalid_ack_timeout_and_wrap();
    test_link_status_uses_existing_ack_tracker();
    return 0;
}
