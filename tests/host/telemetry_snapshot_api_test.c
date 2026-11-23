#include "channel_model.h"
#include "telemetry_snapshot_store.h"

#include <assert.h>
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

static void set_measurement(TlChannelModel *model, uint8_t channel,
                            int16_t temperature_x100, uint32_t timestamp_ms,
                            TlDs18b20Status error) {
    TlChannelMeasurement *measurement = &model->measurement[channel];
    memset(measurement, 0, sizeof(*measurement));
    measurement->present = true;
    measurement->has_valid_measurement = true;
    measurement->temperature_x100 = temperature_x100;
    measurement->measurement_timestamp_ms = timestamp_ms;
    measurement->diagnostic_error = error;
}

int main(void) {
    TlChannelModel model;
    TlChannelModel model_before;
    TlTelemetrySnapshotStore store;
    TlTelemetrySnapshot first_copy;
    TlTelemetrySnapshot second_copy;
    TlTelemetrySnapshot untouched;
    TlDs18b20Rom first_rom = make_rom(1U);
    TlDs18b20Rom replacement_rom = make_rom(2U);
    TlDs18b20Rom third_rom = make_rom(3U);

    tl_channel_model_init(&model);
    tl_telemetry_snapshot_store_init(&store);
    memset(&untouched, 0xA5, sizeof(untouched));
    assert(!tl_telemetry_snapshot_store_copy(&store, &untouched));
    for (size_t i = 0U; i < sizeof(untouched); ++i)
        assert(((const unsigned char *)&untouched)[i] == 0xA5U);
    assert(!tl_telemetry_snapshot_store_copy(&store, NULL));

    assign_committed(&model, 0U, &first_rom, false);
    assign_committed(&model, 1U, &replacement_rom, false);
    set_measurement(&model, 0U, 0, 1000U, TL_DS18B20_STATUS_OK);
    set_measurement(&model, 1U, -1234, 1001U, TL_DS18B20_STATUS_SCRATCHPAD_CRC_ERROR);
    model_before = model;
    assert(tl_telemetry_snapshot_store_update(&store, &model, 1100U));
    assert(tl_telemetry_snapshot_store_copy(&store, &first_copy));
    assert(memcmp(&model, &model_before, sizeof(model)) == 0);
    assert(first_copy.format_version == TL_TELEMETRY_SNAPSHOT_VERSION);
    assert(first_copy.channel_count == TL_LOGICAL_CHANNEL_COUNT);
    assert(first_copy.captured_at_ms == 1100U);
    for (uint8_t i = 0U; i < TL_LOGICAL_CHANNEL_COUNT; ++i)
        assert(first_copy.channels[i].logical_index == i);
    assert(first_copy.channels[0].enabled && first_copy.channels[0].bound);
    assert(first_copy.channels[0].present && first_copy.channels[0].valid);
    assert(first_copy.channels[0].fresh && first_copy.channels[0].temperature_x100 == 0);
    assert(first_copy.channels[0].measurement_timestamp_ms == 1000U);
    assert(first_copy.channels[0].last_error == TL_DS18B20_STATUS_OK);
    assert(first_copy.channels[1].temperature_x100 == -1234);
    assert(first_copy.channels[1].last_error == TL_DS18B20_STATUS_SCRATCHPAD_CRC_ERROR);

    /* Copy-out is read-only and cannot schedule another capture. */
    assert(!tl_telemetry_snapshot_store_update(&store, &model, 1101U));
    assert(tl_telemetry_snapshot_store_copy(&store, &second_copy));
    assert(memcmp(&first_copy, &second_copy, sizeof(first_copy)) == 0);

    /* Draft-only changes cannot alter the stored committed snapshot. */
    tl_channel_begin_draft(&model);
    assert(tl_channel_draft_remove(&model, 0U) == TL_CHANNEL_RESULT_OK);
    assert(tl_telemetry_snapshot_store_update(
        &store, &model, 1100U + TL_TELEMETRY_SNAPSHOT_REFRESH_PERIOD_MS));
    assert(tl_telemetry_snapshot_store_copy(&store, &second_copy));
    assert(second_copy.channels[0].bound && second_copy.channels[0].valid);
    tl_channel_cancel_draft(&model);

    set_measurement(&model, 0U, 2345, 1400U, TL_DS18B20_STATUS_OK);
    assert(tl_telemetry_snapshot_store_update(
        &store, &model, 1100U + 2U * TL_TELEMETRY_SNAPSHOT_REFRESH_PERIOD_MS));
    assert(tl_telemetry_snapshot_store_copy(&store, &second_copy));
    assert(second_copy.channels[0].temperature_x100 == 2345);
    assert(second_copy.captured_at_ms == 1600U);
    assert(first_copy.channels[0].temperature_x100 == 0);
    assert(first_copy.captured_at_ms == 1100U);

    assign_committed(&model, 0U, &third_rom, true);
    assert(tl_telemetry_snapshot_store_update(
        &store, &model, 1100U + 3U * TL_TELEMETRY_SNAPSHOT_REFRESH_PERIOD_MS));
    assert(tl_telemetry_snapshot_store_copy(&store, &second_copy));
    assert(second_copy.channels[0].bound && !second_copy.channels[0].valid);
    assert(second_copy.channels[0].temperature_x100 == 0);

    return 0;
}
