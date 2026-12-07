/*
 * ARM link-smoke consumer for Stage 4C.4-T1.
 *
 * This code is linked only with TL_TIME_MODEL_LINK_SMOKE=ON and is never
 * called by firmware.  It deliberately uses automatic storage only, so the
 * production application gains neither state nor a new runtime path.
 */
#include "device_identity.h"
#include "galileosky_telemetry_encoder.h"
#include "measurement_cycle.h"
#include "rtc_stm32.h"
#include "rtc_trust_core.h"
#include "telemetry_snapshot_store.h"
#include "utc_anchor.h"
#include "utc_service.h"
#include "utc_time_service.h"

#include <stddef.h>
#include <stdint.h>

uint32_t tl_time_model_link_smoke(void) {
    const uint32_t uid[TL_DEVICE_IDENTITY_UID_WORD_COUNT] = {
        UINT32_C(0x01234567), UINT32_C(0x89ABCDEF), UINT32_C(0x10203040)};
    TlRtcTrustMetadata metadata;
    TlRtcTrustObservation observation = {
        .clock_ready = true,
        .calendar_valid = true,
        .unix_seconds = UINT32_C(1735689600),
        .monotonic_ms = 100U};
    TlRtcTrustCore trust;
    TlRtcAdapter rtc_adapter;
    TlUtcAnchor anchor;
    TlUtcService utc_service;
    TlUtcTimeService utc_time_service;
    TlUtcServiceReply utc_reply;
    TlMeasurementCycle cycle;
    TlTelemetrySnapshotStore store;
    TlTelemetrySnapshot snapshot;
    TlMeasurementCycleMetadata measurement;
    TlGalileoskyTelemetryInput packet_input;
    char imei[TL_DEVICE_IDENTITY_GALILEOSKY_ID_BUFFER_SIZE];
    uint8_t packet[TL_GALILEOSKY_TELEMETRY_MAX_PACKET_SIZE];
    size_t packet_size = 0U;
    uint32_t smoke_utc = 0U;
    const TlTelemetryChannel *channel;
    bool copied;
    bool publishable;
    TlGalileoskyTelemetryEncodeStatus encode_status;

    tl_rtc_trust_metadata_prepare(&metadata, observation.unix_seconds);
    tl_rtc_trust_init(&trust, &metadata, &observation);
    (void)tl_rtc_trust_is_trusted(&trust);
    (void)tl_rtc_stm32_make_observer_adapter(&rtc_adapter);
    tl_utc_service_init(&utc_service, 1U);
    utc_reply = tl_utc_service_handle(&utc_service, "UTC,ARM", 0U);
    tl_utc_time_service_init(&utc_time_service, &rtc_adapter, 100U, 101U);
    tl_utc_time_service_poll(&utc_time_service, 1300U, 1301U);
    (void)tl_utc_time_service_lookup(&utc_time_service, 1301U, &smoke_utc);

    tl_utc_anchor_clear(&anchor);
    (void)tl_utc_anchor_update(&anchor, observation.unix_seconds,
                               observation.monotonic_ms,
                               tl_rtc_trust_is_trusted(&trust));

    tl_measurement_cycle_init(&cycle);
    (void)tl_measurement_cycle_begin_conversion(&cycle, observation.monotonic_ms);
    (void)tl_measurement_cycle_conversion_complete(
        &cycle, observation.monotonic_ms, TL_RTC_TRUST_TRUSTED, true,
        observation.unix_seconds, anchor.generation);
    (void)tl_measurement_cycle_record_read(&cycle, 0U, true);
    (void)tl_measurement_cycle_finish(&cycle);

    tl_telemetry_snapshot_store_init(&store);
    store.ready = true;
    store.snapshot.format_version = TL_TELEMETRY_SNAPSHOT_VERSION;
    store.snapshot.channel_count = TL_LOGICAL_CHANNEL_COUNT;
    store.snapshot.channels[0].logical_index = 0U;
    store.snapshot.channels[0].enabled = true;
    store.snapshot.channels[0].bound = true;
    store.snapshot.channels[0].valid = true;
    store.snapshot.channels[0].fresh = true;
    store.snapshot.channels[0].temperature_x100 = 2500;
    store.snapshot.channels[0].measurement_timestamp_ms = observation.monotonic_ms;
    copied = tl_telemetry_snapshot_store_copy(&store, &snapshot);
    channel = tl_telemetry_snapshot_channel(&snapshot, 0U);
    publishable = tl_measurement_cycle_channel_is_publishable(&cycle, channel);

    measurement = cycle.completed_metadata;
    (void)tl_device_identity_build_galileosky_id(uid, imei);
    packet_input = (TlGalileoskyTelemetryInput){
        .snapshot = &snapshot, .measurement = &measurement, .imei = imei};
    encode_status = tl_galileosky_telemetry_build(
        &packet_input, packet, sizeof(packet), &packet_size);

    return (uint32_t)encode_status + (uint32_t)packet_size +
           (copied ? 1U : 0U) + (publishable ? 1U : 0U) + utc_reply.nonce + smoke_utc;
}
