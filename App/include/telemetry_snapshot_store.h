#ifndef TL_TELEMETRY_SNAPSHOT_STORE_H
#define TL_TELEMETRY_SNAPSHOT_STORE_H

#include "telemetry_snapshot.h"
#include "measurement_cycle.h"

#include <stdbool.h>
#include <stdint.h>

enum { TL_TELEMETRY_SNAPSHOT_REFRESH_PERIOD_MS = 250U };

typedef struct {
    TlTelemetrySnapshot snapshot;
    TlMeasurementCycleMetadata measurement;
    uint32_t next_capture_ms;
    bool ready;
} TlTelemetrySnapshotStore;

void tl_telemetry_snapshot_store_init(TlTelemetrySnapshotStore *store);
bool tl_telemetry_snapshot_store_update(TlTelemetrySnapshotStore *store,
                                        const TlChannelModel *model,
                                        uint32_t now_ms);
bool tl_telemetry_snapshot_store_update_cycle(TlTelemetrySnapshotStore *store,
                                              const TlChannelModel *model,
                                              const TlMeasurementCycle *cycle,
                                              uint32_t now_ms);
const TlTelemetrySnapshot *tl_telemetry_snapshot_store_snapshot(
    const TlTelemetrySnapshotStore *store);
/* Copies the already captured store value without scheduling a capture. */
bool tl_telemetry_snapshot_store_copy(const TlTelemetrySnapshotStore *store,
                                      TlTelemetrySnapshot *out_snapshot);
bool tl_telemetry_snapshot_store_measurement_copy(
    const TlTelemetrySnapshotStore *store, TlMeasurementCycleMetadata *out_metadata);

#endif /* TL_TELEMETRY_SNAPSHOT_STORE_H */
