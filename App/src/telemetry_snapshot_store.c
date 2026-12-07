#include "telemetry_snapshot_store.h"

#include <string.h>

static bool deadline_reached(uint32_t now_ms, uint32_t deadline_ms) {
    return (uint32_t)(now_ms - deadline_ms) < UINT32_C(0x80000000);
}

void tl_telemetry_snapshot_store_init(TlTelemetrySnapshotStore *store) {
    if (store != NULL) memset(store, 0, sizeof(*store));
}

bool tl_telemetry_snapshot_store_update(TlTelemetrySnapshotStore *store,
                                        const TlChannelModel *model,
                                        uint32_t now_ms) {
    if (store == NULL || model == NULL) return false;
    if (store->ready && !deadline_reached(now_ms, store->next_capture_ms)) return false;

    tl_telemetry_snapshot_capture(&store->snapshot, model, now_ms);
    store->next_capture_ms = now_ms + TL_TELEMETRY_SNAPSHOT_REFRESH_PERIOD_MS;
    store->ready = true;
    return true;
}

bool tl_telemetry_snapshot_store_update_cycle(TlTelemetrySnapshotStore *store,
                                              const TlChannelModel *model,
                                              const TlMeasurementCycle *cycle,
                                              uint32_t now_ms) {
    const TlMeasurementCycleMetadata *metadata;

    if (store == NULL || model == NULL) return false;
    if (store->ready && !deadline_reached(now_ms, store->next_capture_ms)) return false;

    tl_telemetry_snapshot_capture_cycle(&store->snapshot, model, cycle, now_ms);
    memset(&store->measurement, 0, sizeof(store->measurement));
    metadata = tl_measurement_cycle_completed_metadata(cycle);
    if (metadata != NULL) store->measurement = *metadata;
    store->next_capture_ms = now_ms + TL_TELEMETRY_SNAPSHOT_REFRESH_PERIOD_MS;
    store->ready = true;
    return true;
}

const TlTelemetrySnapshot *tl_telemetry_snapshot_store_snapshot(
    const TlTelemetrySnapshotStore *store) {
    return store != NULL && store->ready ? &store->snapshot : NULL;
}

bool tl_telemetry_snapshot_store_copy(const TlTelemetrySnapshotStore *store,
                                      TlTelemetrySnapshot *out_snapshot) {
    if (store == NULL || out_snapshot == NULL || !store->ready) return false;
    memcpy(out_snapshot, &store->snapshot, sizeof(*out_snapshot));
    return true;
}

bool tl_telemetry_snapshot_store_measurement_copy(
    const TlTelemetrySnapshotStore *store, TlMeasurementCycleMetadata *out_metadata) {
    if (store == NULL || out_metadata == NULL || !store->ready) return false;
    *out_metadata = store->measurement;
    return true;
}
