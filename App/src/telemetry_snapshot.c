#include "telemetry_snapshot.h"
#include "measurement_cycle.h"

#include <string.h>

void tl_telemetry_snapshot_capture(TlTelemetrySnapshot *snapshot,
                                   const TlChannelModel *model,
                                   uint32_t captured_at_ms) {
    if (snapshot == NULL || model == NULL) return;

    memset(snapshot, 0, sizeof(*snapshot));
    snapshot->format_version = TL_TELEMETRY_SNAPSHOT_VERSION;
    snapshot->channel_count = TL_LOGICAL_CHANNEL_COUNT;
    snapshot->captured_at_ms = captured_at_ms;

    for (uint8_t i = 0U; i < TL_LOGICAL_CHANNEL_COUNT; ++i) {
        const TlChannelConfiguration *configuration = &model->committed[i];
        const TlChannelMeasurement *measurement = &model->measurement[i];
        TlTelemetryChannel *channel = &snapshot->channels[i];

        channel->logical_index = i;
        channel->enabled = configuration->enabled;
        channel->bound = configuration->assigned;
        if (!channel->enabled || !channel->bound) continue;

        channel->present = measurement->present;
        channel->valid = channel->present && measurement->has_valid_measurement;
        channel->fresh = channel->valid &&
                         (uint32_t)(captured_at_ms - measurement->measurement_timestamp_ms) <=
                             TL_CHANNEL_FRESHNESS_MS;
        channel->last_error = measurement->diagnostic_error;
        if (channel->valid) {
            channel->temperature_x100 = measurement->temperature_x100;
            channel->measurement_timestamp_ms = measurement->measurement_timestamp_ms;
        }
    }
}

void tl_telemetry_snapshot_capture_cycle(TlTelemetrySnapshot *snapshot,
                                         const TlChannelModel *model,
                                         const TlMeasurementCycle *cycle,
                                         uint32_t captured_at_ms) {
    const TlMeasurementCycleMetadata *metadata;

    tl_telemetry_snapshot_capture(snapshot, model, captured_at_ms);
    if (snapshot == NULL) return;
    metadata = tl_measurement_cycle_completed_metadata(cycle);
    for (uint8_t index = 0U; index < TL_LOGICAL_CHANNEL_COUNT; ++index) {
        TlTelemetryChannel *channel = &snapshot->channels[index];

        if (!channel->enabled || !channel->bound) continue;
        if (metadata == NULL ||
            !tl_measurement_cycle_completed_channel_matches(cycle, index) ||
            channel->measurement_timestamp_ms != metadata->cycle_reference_ms) {
            /* A retained value from an earlier cycle must never be emitted as
               a measurement of the most recently completed common Convert T. */
            channel->valid = false;
            channel->fresh = false;
            channel->temperature_x100 = 0;
            channel->measurement_timestamp_ms = 0U;
        }
    }
}

const TlTelemetryChannel *tl_telemetry_snapshot_channel(
    const TlTelemetrySnapshot *snapshot, uint8_t logical_index) {
    return snapshot != NULL && logical_index < snapshot->channel_count &&
                   logical_index < TL_LOGICAL_CHANNEL_COUNT
               ? &snapshot->channels[logical_index]
               : NULL;
}

bool tl_telemetry_channel_has_temperature(const TlTelemetryChannel *channel) {
    return channel != NULL && channel->valid;
}
