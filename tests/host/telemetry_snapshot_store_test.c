#include "channel_model.h"
#include "measurement_cycle.h"
#include "telemetry_snapshot_store.h"

#include <assert.h>
#include <limits.h>
#include <string.h>

static TlDs18b20Rom make_rom(uint8_t serial) {
    TlDs18b20Rom rom = {{0}};
    rom.bytes[0] = 0x28U;
    for (uint8_t i = 1U; i < 7U; ++i) rom.bytes[i] = (uint8_t)(serial + i);
    rom.bytes[7] = tl_ds18b20_crc8(rom.bytes, 7U);
    return rom;
}

static void assign_committed(TlChannelModel *model, uint8_t channel,
                             const TlDs18b20Rom *rom, bool replace) {
    tl_channel_begin_draft(model);
    assert(tl_channel_draft_assign(model, channel, rom, replace) == TL_CHANNEL_RESULT_OK);
    assert(tl_channel_apply_draft(model) == TL_CHANNEL_RESULT_OK);
}

static void set_measurement(TlChannelModel *model, uint8_t channel, bool present,
                            bool has_valid_measurement, int16_t temperature_x100,
                            uint32_t timestamp_ms, TlDs18b20Status error) {
    TlChannelMeasurement *measurement = &model->measurement[channel];
    memset(measurement, 0, sizeof(*measurement));
    measurement->present = present;
    measurement->has_valid_measurement = has_valid_measurement;
    measurement->temperature_x100 = temperature_x100;
    measurement->measurement_timestamp_ms = timestamp_ms;
    measurement->diagnostic_error = error;
}

int main(void) {
    TlChannelModel model;
    TlTelemetrySnapshotStore store;
    TlDs18b20Rom first_rom = make_rom(1U);
    TlDs18b20Rom replacement_rom = make_rom(2U);
    const TlTelemetrySnapshot *snapshot;
    TlChannelModel before;
    TlMeasurementCycle cycle;
    TlTelemetrySnapshotStore cycle_store;
    TlMeasurementCycleMetadata cycle_metadata;

    tl_channel_model_init(&model);
    tl_telemetry_snapshot_store_init(&store);
    assert(tl_telemetry_snapshot_store_snapshot(&store) == NULL);
    assert(tl_telemetry_snapshot_store_update(&store, &model, 0U));
    snapshot = tl_telemetry_snapshot_store_snapshot(&store);
    assert(snapshot != NULL && snapshot->captured_at_ms == 0U);
    for (uint8_t i = 0U; i < TL_LOGICAL_CHANNEL_COUNT; ++i) {
        assert(snapshot->channels[i].logical_index == i);
        assert(snapshot->channels[i].enabled && !snapshot->channels[i].bound);
        assert(!snapshot->channels[i].valid && !snapshot->channels[i].fresh);
    }
    assert(!tl_telemetry_snapshot_store_update(&store, &model, 1U));
    assert(!tl_telemetry_snapshot_store_update(
        &store, &model, TL_TELEMETRY_SNAPSHOT_REFRESH_PERIOD_MS - 1U));
    assert(tl_telemetry_snapshot_store_update(&store, &model,
                                              TL_TELEMETRY_SNAPSHOT_REFRESH_PERIOD_MS));

    assign_committed(&model, 0U, &first_rom, false);
    set_measurement(&model, 0U, true, true, 0, 500U, TL_DS18B20_STATUS_OK);
    assert(!tl_telemetry_snapshot_store_update(&store, &model, 251U));
    assert(tl_telemetry_snapshot_store_update(&store, &model, 500U));
    snapshot = tl_telemetry_snapshot_store_snapshot(&store);
    assert(snapshot->channels[0].valid && snapshot->channels[0].fresh);
    assert(snapshot->channels[0].temperature_x100 == 0);

    set_measurement(&model, 0U, true, true, -1234, 1000U, TL_DS18B20_STATUS_OK);
    assert(tl_telemetry_snapshot_store_update(&store, &model, 1000U));
    snapshot = tl_telemetry_snapshot_store_snapshot(&store);
    assert(snapshot->channels[0].temperature_x100 == -1234);
    assert(tl_telemetry_snapshot_store_update(&store, &model, 4000U));
    assert(tl_telemetry_snapshot_store_snapshot(&store)->channels[0].fresh);
    assert(tl_telemetry_snapshot_store_update(&store, &model, 4250U));
    assert(!tl_telemetry_snapshot_store_snapshot(&store)->channels[0].fresh);
    set_measurement(&model, 0U, true, true, 2345, 4251U, TL_DS18B20_STATUS_OK);
    assert(!tl_telemetry_snapshot_store_update(&store, &model, 4251U));
    assert(tl_telemetry_snapshot_store_update(&store, &model, 4500U));
    assert(tl_telemetry_snapshot_store_snapshot(&store)->channels[0].fresh);
    assert(tl_telemetry_snapshot_store_snapshot(&store)->channels[0].temperature_x100 == 2345);

    /* Draft-only replace and remove never change the published committed view. */
    tl_channel_begin_draft(&model);
    assert(tl_channel_draft_assign(&model, 0U, &replacement_rom, true) == TL_CHANNEL_RESULT_OK);
    assert(tl_telemetry_snapshot_store_update(&store, &model, 4750U));
    assert(tl_telemetry_snapshot_store_snapshot(&store)->channels[0].temperature_x100 == 2345);
    assert(tl_channel_draft_remove(&model, 0U) == TL_CHANNEL_RESULT_OK);
    tl_channel_cancel_draft(&model);
    assert(tl_telemetry_snapshot_store_update(&store, &model, 5000U));
    assert(tl_telemetry_snapshot_store_snapshot(&store)->channels[0].bound);
    assert(tl_telemetry_snapshot_store_snapshot(&store)->channels[0].temperature_x100 == 2345);

    assign_committed(&model, 0U, &replacement_rom, true);
    assert(tl_telemetry_snapshot_store_update(&store, &model, 5250U));
    snapshot = tl_telemetry_snapshot_store_snapshot(&store);
    assert(snapshot->channels[0].bound && !snapshot->channels[0].valid);
    assert(snapshot->channels[0].temperature_x100 == 0);
    set_measurement(&model, 0U, false, false, 0, 0U, TL_DS18B20_STATUS_NOT_PRESENT);
    assert(tl_telemetry_snapshot_store_update(&store, &model, 5500U));
    assert(!tl_telemetry_snapshot_store_snapshot(&store)->channels[0].present);
    set_measurement(&model, 0U, true, true, 3456, 5501U, TL_DS18B20_STATUS_OK);
    assert(tl_telemetry_snapshot_store_update(&store, &model, 5750U));
    assert(tl_telemetry_snapshot_store_snapshot(&store)->channels[0].fresh);
    assert(tl_telemetry_snapshot_store_snapshot(&store)->channels[0].temperature_x100 == 3456);

    tl_channel_begin_draft(&model);
    assert(tl_channel_draft_set_enabled(&model, 0U, false) == TL_CHANNEL_RESULT_OK);
    assert(tl_channel_apply_draft(&model) == TL_CHANNEL_RESULT_OK);
    assert(tl_telemetry_snapshot_store_update(&store, &model, 6000U));
    assert(!tl_telemetry_snapshot_store_snapshot(&store)->channels[0].enabled);
    assert(!tl_telemetry_snapshot_store_snapshot(&store)->channels[0].valid);
    tl_channel_begin_draft(&model);
    assert(tl_channel_draft_set_enabled(&model, 0U, true) == TL_CHANNEL_RESULT_OK);
    assert(tl_channel_apply_draft(&model) == TL_CHANNEL_RESULT_OK);
    assert(tl_telemetry_snapshot_store_update(&store, &model, 6250U));
    assert(tl_telemetry_snapshot_store_snapshot(&store)->channels[0].valid);

    /* Integration route: a model value is publishable only if it belongs to
       the completed shared Convert T cycle.  The separate metadata preserves
       the public TlTelemetrySnapshot ABI for a future packet builder. */
    tl_measurement_cycle_init(&cycle);
    tl_telemetry_snapshot_store_init(&cycle_store);
    set_measurement(&model, 0U, true, true, 4321, 7000U, TL_DS18B20_STATUS_OK);
    assert(tl_measurement_cycle_begin_conversion(&cycle, 6251U));
    assert(tl_measurement_cycle_conversion_complete(
        &cycle, 7000U, TL_RTC_TRUST_TRUSTED, true, UINT32_C(2208988800), 41U));
    assert(tl_measurement_cycle_record_read(&cycle, 0U, true));
    assert(tl_measurement_cycle_finish(&cycle));
    assert(tl_telemetry_snapshot_store_update_cycle(&cycle_store, &model, &cycle, 7050U));
    snapshot = tl_telemetry_snapshot_store_snapshot(&cycle_store);
    assert(snapshot != NULL && snapshot->channels[0].valid &&
           snapshot->channels[0].measurement_timestamp_ms == 7000U &&
           snapshot->channels[0].temperature_x100 == 4321);
    assert(tl_telemetry_snapshot_store_measurement_copy(&cycle_store, &cycle_metadata));
    assert(cycle_metadata.utc_valid && cycle_metadata.utc_trusted &&
           cycle_metadata.utc_seconds == UINT32_C(2208988800) &&
           cycle_metadata.utc_anchor_generation == 41U);

    /* A retained reading from the prior cycle is not relabelled with the new
       timestamp when this cycle's ROM read fails. */
    assert(tl_measurement_cycle_begin_conversion(&cycle, 7250U));
    assert(tl_measurement_cycle_conversion_complete(
        &cycle, 8000U, TL_RTC_TRUST_UNTRUSTED, false, 0U, 0U));
    assert(tl_measurement_cycle_record_read(&cycle, 0U, false));
    assert(tl_measurement_cycle_finish(&cycle));
    assert(tl_telemetry_snapshot_store_update_cycle(&cycle_store, &model, &cycle, 8000U));
    snapshot = tl_telemetry_snapshot_store_snapshot(&cycle_store);
    assert(snapshot != NULL && !snapshot->channels[0].valid &&
           !snapshot->channels[0].fresh &&
           snapshot->channels[0].measurement_timestamp_ms == 0U);
    assert(tl_telemetry_snapshot_store_measurement_copy(&cycle_store, &cycle_metadata));
    assert(!cycle_metadata.utc_valid &&
           cycle_metadata.trust_state == TL_RTC_TRUST_UNTRUSTED);

    before = model;
    assert(!tl_telemetry_snapshot_store_update(&store, &model, 6251U));
    assert(memcmp(&model, &before, sizeof(model)) == 0);

    tl_telemetry_snapshot_store_init(&store);
    assert(tl_telemetry_snapshot_store_update(&store, &model, UINT32_MAX - 100U));
    assert(!tl_telemetry_snapshot_store_update(&store, &model, 148U));
    assert(tl_telemetry_snapshot_store_update(&store, &model, 149U));
    assert(!tl_telemetry_snapshot_store_update(NULL, &model, 0U));
    assert(!tl_telemetry_snapshot_store_update(&store, NULL, 0U));

    return 0;
}
