#include "measurement_cycle.h"

#include <string.h>

void tl_measurement_cycle_init(TlMeasurementCycle *cycle) {
    if (cycle != NULL) memset(cycle, 0, sizeof(*cycle));
}

bool tl_measurement_cycle_begin_conversion(TlMeasurementCycle *cycle,
                                           uint32_t reference_ms) {
    uint32_t next_id;

    if (cycle == NULL || cycle->state != TL_MEASUREMENT_CYCLE_IDLE) return false;
    next_id = cycle->metadata.cycle_id + 1U;
    if (next_id == 0U) next_id = 1U;
    cycle->metadata.cycle_id = next_id;
    cycle->metadata.cycle_reference_ms = reference_ms;
    cycle->metadata.utc_seconds = 0U;
    cycle->metadata.utc_anchor_generation = 0U;
    cycle->metadata.trust_state = TL_RTC_TRUST_UNINITIALIZED;
    cycle->metadata.utc_valid = false;
    cycle->metadata.utc_trusted = false;
    cycle->metadata.ready = false;
    memset(cycle->channels, 0, sizeof(cycle->channels));
    cycle->state = TL_MEASUREMENT_CYCLE_CONVERTING;
    return true;
}

bool tl_measurement_cycle_conversion_complete(TlMeasurementCycle *cycle,
                                              uint32_t completed_ms,
                                              TlRtcTrustState trust_state,
                                              bool utc_valid,
                                              uint32_t utc_seconds,
                                              uint32_t utc_anchor_generation) {
    if (cycle == NULL || cycle->state != TL_MEASUREMENT_CYCLE_CONVERTING) return false;
    cycle->metadata.cycle_reference_ms = completed_ms;
    cycle->metadata.trust_state = trust_state;
    /* A calendar reading is publishable only while the trust state and the
       anchor lookup agree.  This also keeps an accidental caller from
       labelling UNTRUSTED or VERIFYING time as UTC telemetry. */
    utc_valid = utc_valid && trust_state == TL_RTC_TRUST_TRUSTED;
    cycle->metadata.utc_valid = utc_valid;
    cycle->metadata.utc_trusted = trust_state == TL_RTC_TRUST_TRUSTED;
    cycle->metadata.utc_seconds = utc_valid ? utc_seconds : 0U;
    cycle->metadata.utc_anchor_generation = utc_valid ? utc_anchor_generation : 0U;
    cycle->state = TL_MEASUREMENT_CYCLE_READING;
    return true;
}

bool tl_measurement_cycle_record_read(TlMeasurementCycle *cycle,
                                      uint8_t logical_index, bool success) {
    TlMeasurementCycleChannel *channel;

    if (cycle == NULL || cycle->state != TL_MEASUREMENT_CYCLE_READING ||
        logical_index >= TL_LOGICAL_CHANNEL_COUNT) {
        return false;
    }
    channel = &cycle->channels[logical_index];
    channel->cycle_id = cycle->metadata.cycle_id;
    channel->measured_ok = success;
    return true;
}

bool tl_measurement_cycle_finish(TlMeasurementCycle *cycle) {
    if (cycle == NULL || cycle->state != TL_MEASUREMENT_CYCLE_READING) return false;
    cycle->metadata.ready = true;
    cycle->completed_metadata = cycle->metadata;
    memcpy(cycle->completed_channels, cycle->channels,
           sizeof(cycle->completed_channels));
    cycle->state = TL_MEASUREMENT_CYCLE_IDLE;
    return true;
}

void tl_measurement_cycle_abort(TlMeasurementCycle *cycle) {
    if (cycle == NULL) return;
    cycle->metadata.ready = false;
    memset(cycle->channels, 0, sizeof(cycle->channels));
    cycle->state = TL_MEASUREMENT_CYCLE_IDLE;
}

bool tl_measurement_cycle_channel_matches(const TlMeasurementCycle *cycle,
                                          uint8_t logical_index) {
    return cycle != NULL && cycle->metadata.ready &&
           logical_index < TL_LOGICAL_CHANNEL_COUNT &&
           cycle->channels[logical_index].measured_ok &&
           cycle->channels[logical_index].cycle_id == cycle->metadata.cycle_id;
}

bool tl_measurement_cycle_channel_is_publishable(
    const TlMeasurementCycle *cycle, const TlTelemetryChannel *channel) {
    return channel != NULL && channel->logical_index < TL_LOGICAL_CHANNEL_COUNT &&
           channel->enabled && channel->bound && channel->valid && channel->fresh &&
           tl_measurement_cycle_channel_matches(cycle, channel->logical_index);
}

bool tl_measurement_cycle_has_measurements(const TlMeasurementCycle *cycle) {
    if (cycle == NULL || !cycle->metadata.ready) return false;
    for (uint8_t index = 0U; index < TL_LOGICAL_CHANNEL_COUNT; ++index) {
        if (tl_measurement_cycle_channel_matches(cycle, index)) return true;
    }
    return false;
}

const TlMeasurementCycleMetadata *tl_measurement_cycle_completed_metadata(
    const TlMeasurementCycle *cycle) {
    return cycle != NULL && cycle->completed_metadata.ready
               ? &cycle->completed_metadata
               : NULL;
}

bool tl_measurement_cycle_completed_channel_matches(const TlMeasurementCycle *cycle,
                                                    uint8_t logical_index) {
    return cycle != NULL && cycle->completed_metadata.ready &&
           logical_index < TL_LOGICAL_CHANNEL_COUNT &&
           cycle->completed_channels[logical_index].measured_ok &&
           cycle->completed_channels[logical_index].cycle_id ==
               cycle->completed_metadata.cycle_id;
}
