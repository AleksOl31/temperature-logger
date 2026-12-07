#ifndef TL_MEASUREMENT_CYCLE_H
#define TL_MEASUREMENT_CYCLE_H

#include "telemetry_snapshot.h"
#include "rtc_trust_core.h"

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    TL_MEASUREMENT_CYCLE_IDLE = 0,
    TL_MEASUREMENT_CYCLE_CONVERTING,
    TL_MEASUREMENT_CYCLE_READING
} TlMeasurementCycleState;

typedef struct {
    uint32_t cycle_id;
    /* First foreground observation that the shared Convert T interval ended.
       It is a programmatic ready event, not a hardware edge timestamp. */
    uint32_t cycle_reference_ms;
    uint32_t utc_seconds;
    uint32_t utc_anchor_generation;
    TlRtcTrustState trust_state;
    bool utc_valid;
    bool utc_trusted;
    bool ready;
} TlMeasurementCycleMetadata;

typedef struct {
    uint32_t cycle_id;
    bool measured_ok;
} TlMeasurementCycleChannel;

typedef struct TlMeasurementCycle {
    TlMeasurementCycleMetadata metadata;
    TlMeasurementCycleChannel channels[TL_LOGICAL_CHANNEL_COUNT];
    TlMeasurementCycleMetadata completed_metadata;
    TlMeasurementCycleChannel completed_channels[TL_LOGICAL_CHANNEL_COUNT];
    TlMeasurementCycleState state;
} TlMeasurementCycle;

void tl_measurement_cycle_init(TlMeasurementCycle *cycle);
bool tl_measurement_cycle_begin_conversion(TlMeasurementCycle *cycle,
                                           uint32_t reference_ms);
bool tl_measurement_cycle_conversion_complete(TlMeasurementCycle *cycle,
                                              uint32_t completed_ms,
                                              TlRtcTrustState trust_state,
                                              bool utc_valid,
                                              uint32_t utc_seconds,
                                              uint32_t utc_anchor_generation);
bool tl_measurement_cycle_record_read(TlMeasurementCycle *cycle,
                                      uint8_t logical_index, bool success);
bool tl_measurement_cycle_finish(TlMeasurementCycle *cycle);
void tl_measurement_cycle_abort(TlMeasurementCycle *cycle);
bool tl_measurement_cycle_channel_matches(const TlMeasurementCycle *cycle,
                                          uint8_t logical_index);
bool tl_measurement_cycle_channel_is_publishable(
    const TlMeasurementCycle *cycle, const TlTelemetryChannel *channel);
bool tl_measurement_cycle_has_measurements(const TlMeasurementCycle *cycle);
const TlMeasurementCycleMetadata *tl_measurement_cycle_completed_metadata(
    const TlMeasurementCycle *cycle);
bool tl_measurement_cycle_completed_channel_matches(const TlMeasurementCycle *cycle,
                                                    uint8_t logical_index);

#endif /* TL_MEASUREMENT_CYCLE_H */
