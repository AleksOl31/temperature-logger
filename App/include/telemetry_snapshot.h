#ifndef TL_TELEMETRY_SNAPSHOT_H
#define TL_TELEMETRY_SNAPSHOT_H

#include "channel_model.h"

#include <stdbool.h>
#include <stdint.h>

enum { TL_TELEMETRY_SNAPSHOT_VERSION = 1U };

typedef struct {
    uint8_t logical_index;
    bool enabled;
    bool bound;
    bool present;
    bool valid;
    bool fresh;
    int16_t temperature_x100;
    uint32_t measurement_timestamp_ms;
    TlDs18b20Status last_error;
} TlTelemetryChannel;

typedef struct {
    uint16_t format_version;
    uint8_t channel_count;
    uint8_t reserved;
    uint32_t captured_at_ms;
    TlTelemetryChannel channels[TL_LOGICAL_CHANNEL_COUNT];
} TlTelemetrySnapshot;

_Static_assert(TL_LOGICAL_CHANNEL_COUNT == 10U,
               "Telemetry snapshot is defined for ten logical channels");
_Static_assert(sizeof(((TlTelemetrySnapshot *)0)->channels) /
                       sizeof(TlTelemetryChannel) == TL_LOGICAL_CHANNEL_COUNT,
               "Telemetry snapshot channel array must match the model");

void tl_telemetry_snapshot_capture(TlTelemetrySnapshot *snapshot,
                                   const TlChannelModel *model,
                                   uint32_t captured_at_ms);
const TlTelemetryChannel *tl_telemetry_snapshot_channel(
    const TlTelemetrySnapshot *snapshot, uint8_t logical_index);
bool tl_telemetry_channel_has_temperature(const TlTelemetryChannel *channel);

#endif /* TL_TELEMETRY_SNAPSHOT_H */
