#include "measurement_cycle.h"

#include <assert.h>
#include <stdio.h>

static TlTelemetryChannel usable_channel(uint8_t logical_index,
                                         uint32_t timestamp_ms) {
    TlTelemetryChannel channel = {0};
    channel.logical_index = logical_index;
    channel.enabled = true;
    channel.bound = true;
    channel.valid = true;
    channel.fresh = true;
    channel.measurement_timestamp_ms = timestamp_ms;
    return channel;
}

int main(void) {
    TlMeasurementCycle cycle;
    const TlMeasurementCycleMetadata *metadata;
    TlTelemetryChannel current;
    TlTelemetryChannel retained;

    tl_measurement_cycle_init(&cycle);
    assert(tl_measurement_cycle_begin_conversion(&cycle, 100U));
    assert(cycle.metadata.cycle_id == 1U);
    assert(!tl_measurement_cycle_begin_conversion(&cycle, 101U));

    /* 850 ms is the first programmed observation after the common Convert T
       interval, not the later time at which a particular ROM is read. */
    assert(tl_measurement_cycle_conversion_complete(
        &cycle, 850U, TL_RTC_TRUST_UNTRUSTED, false, 0U, 0U));
    assert(cycle.metadata.cycle_reference_ms == 850U);
    assert(!cycle.metadata.utc_valid);
    assert(!cycle.metadata.utc_trusted);
    assert(tl_measurement_cycle_record_read(&cycle, 0U, true));
    assert(tl_measurement_cycle_record_read(&cycle, 1U, false));
    assert(tl_measurement_cycle_finish(&cycle));
    current = usable_channel(0U, 850U);
    retained = usable_channel(1U, 700U);
    assert(tl_measurement_cycle_has_measurements(&cycle));
    assert(tl_measurement_cycle_channel_matches(&cycle, 0U));
    assert(!tl_measurement_cycle_channel_matches(&cycle, 1U));
    assert(!tl_measurement_cycle_channel_is_publishable(&cycle, &retained));
    assert(tl_measurement_cycle_channel_is_publishable(&cycle, &current));
    metadata = tl_measurement_cycle_completed_metadata(&cycle);
    assert(metadata != NULL && metadata->cycle_id == 1U &&
           metadata->cycle_reference_ms == 850U && !metadata->utc_valid);
    assert(tl_measurement_cycle_completed_channel_matches(&cycle, 0U));
    assert(!tl_measurement_cycle_completed_channel_matches(&cycle, 1U));

    /* A transition to TRUSTED applies to new cycles only.  The previous
       completed metadata remains untrusted and is never patched retroactively. */
    assert(tl_measurement_cycle_begin_conversion(&cycle, 1100U));
    assert(cycle.metadata.cycle_id == 2U);
    assert(tl_measurement_cycle_conversion_complete(
        &cycle, 1850U, TL_RTC_TRUST_TRUSTED, true, UINT32_C(2208988800), 17U));
    assert(tl_measurement_cycle_record_read(&cycle, 0U, true));
    assert(tl_measurement_cycle_finish(&cycle));
    metadata = tl_measurement_cycle_completed_metadata(&cycle);
    assert(metadata != NULL && metadata->utc_valid && metadata->utc_trusted &&
           metadata->utc_seconds == UINT32_C(2208988800) &&
           metadata->utc_anchor_generation == 17U);

    /* Loss of trust prevents a new UTC value without blocking the cycle. */
    assert(tl_measurement_cycle_begin_conversion(&cycle, 2100U));
    assert(tl_measurement_cycle_conversion_complete(
        &cycle, 2850U, TL_RTC_TRUST_FAULT, false, 0U, 0U));
    assert(tl_measurement_cycle_record_read(&cycle, 0U, false));
    assert(tl_measurement_cycle_finish(&cycle));
    assert(!tl_measurement_cycle_has_measurements(&cycle));
    metadata = tl_measurement_cycle_completed_metadata(&cycle);
    assert(metadata != NULL && metadata->trust_state == TL_RTC_TRUST_FAULT &&
           !metadata->utc_valid && !metadata->utc_trusted);

    /* Unsigned tick arithmetic permits the start/readiness boundary to wrap. */
    cycle.metadata.cycle_id = UINT32_MAX;
    assert(tl_measurement_cycle_begin_conversion(&cycle, UINT32_MAX - 100U));
    assert(cycle.metadata.cycle_id == 1U);
    assert(tl_measurement_cycle_conversion_complete(
        &cycle, 649U, TL_RTC_TRUST_TRUSTED, true, UINT32_C(2208988801), 18U));
    assert(tl_measurement_cycle_record_read(&cycle, 0U, true));
    assert(tl_measurement_cycle_finish(&cycle));
    metadata = tl_measurement_cycle_completed_metadata(&cycle);
    assert(metadata != NULL && metadata->cycle_reference_ms == 649U &&
           metadata->utc_seconds == UINT32_C(2208988801));

    assert(tl_measurement_cycle_begin_conversion(&cycle, 2200U));
    tl_measurement_cycle_abort(&cycle);
    assert(!cycle.metadata.ready);
    puts("measurement cycle: trust, delayed read, error and wrap scenarios passed");
    return 0;
}
