#include "channel_model.h"
#include "telemetry_snapshot.h"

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
                             const TlDs18b20Rom *rom) {
    tl_channel_begin_draft(model);
    assert(tl_channel_draft_assign(model, channel, rom, false) == TL_CHANNEL_RESULT_OK);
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

static void assert_invalid(const TlTelemetryChannel *channel, uint8_t index) {
    assert(channel != NULL);
    assert(channel->logical_index == index);
    assert(!channel->valid);
    assert(!channel->fresh);
    assert(channel->temperature_x100 == 0);
    assert(channel->measurement_timestamp_ms == 0U);
}

int main(void) {
    TlChannelModel model;
    TlChannelModel disabled_model;
    TlTelemetrySnapshot first, second;
    TlDs18b20Rom rom[TL_LOGICAL_CHANNEL_COUNT];
    TlChannelModel model_before;

    tl_channel_model_init(&model);
    tl_telemetry_snapshot_capture(&first, &model, 100U);
    assert(first.format_version == TL_TELEMETRY_SNAPSHOT_VERSION);
    assert(first.channel_count == TL_LOGICAL_CHANNEL_COUNT);
    assert(first.captured_at_ms == 100U);
    for (uint8_t i = 0U; i < TL_LOGICAL_CHANNEL_COUNT; ++i) {
        const TlTelemetryChannel *channel = tl_telemetry_snapshot_channel(&first, i);
        assert(channel->enabled);
        assert(!channel->bound);
        assert(!channel->present);
        assert_invalid(channel, i);
    }
    assert(tl_telemetry_snapshot_channel(&first, TL_LOGICAL_CHANNEL_COUNT) == NULL);
    assert(tl_telemetry_snapshot_channel(NULL, 0U) == NULL);
    assert(!tl_telemetry_channel_has_temperature(NULL));

    tl_channel_model_init(&disabled_model);
    tl_channel_begin_draft(&disabled_model);
    for (uint8_t i = 0U; i < TL_LOGICAL_CHANNEL_COUNT; ++i) {
        assert(tl_channel_draft_set_enabled(&disabled_model, i, false) ==
               TL_CHANNEL_RESULT_OK);
    }
    assert(tl_channel_apply_draft(&disabled_model) == TL_CHANNEL_RESULT_OK);
    tl_telemetry_snapshot_capture(&first, &disabled_model, 101U);
    for (uint8_t i = 0U; i < TL_LOGICAL_CHANNEL_COUNT; ++i) {
        assert(!first.channels[i].enabled);
        assert_invalid(&first.channels[i], i);
    }

    for (uint8_t i = 0U; i < TL_LOGICAL_CHANNEL_COUNT; ++i) {
        rom[i] = make_rom((uint8_t)(i + 1U));
        assign_committed(&model, i, &rom[i]);
        set_measurement(&model, i, true, true, (int16_t)(-5500 + (int16_t)(i * 2000U)),
                        1000U, TL_DS18B20_STATUS_OK);
    }
    tl_telemetry_snapshot_capture(&first, &model, 4000U);
    for (uint8_t i = 0U; i < TL_LOGICAL_CHANNEL_COUNT; ++i) {
        const TlTelemetryChannel *channel = &first.channels[i];
        assert(channel->enabled && channel->bound && channel->present);
        assert(channel->valid && channel->fresh);
        assert(channel->temperature_x100 == (int16_t)(-5500 + (int16_t)(i * 2000U)));
        assert(channel->last_error == TL_DS18B20_STATUS_OK);
        assert(tl_telemetry_channel_has_temperature(channel));
    }

    set_measurement(&model, 0U, true, true, 0, 1000U, TL_DS18B20_STATUS_OK);
    set_measurement(&model, 1U, true, true, -5500, 1000U, TL_DS18B20_STATUS_OK);
    set_measurement(&model, 2U, true, true, 12500, 1000U, TL_DS18B20_STATUS_OK);
    tl_telemetry_snapshot_capture(&first, &model, 1000U);
    assert(first.channels[0].temperature_x100 == 0);
    assert(first.channels[1].temperature_x100 == -5500);
    assert(first.channels[2].temperature_x100 == 12500);

    tl_telemetry_snapshot_capture(&first, &model, 3999U);
    assert(first.channels[0].fresh);
    tl_telemetry_snapshot_capture(&first, &model, 4000U);
    assert(first.channels[0].fresh);
    tl_telemetry_snapshot_capture(&first, &model, 4001U);
    assert(!first.channels[0].fresh && first.channels[0].valid);
    set_measurement(&model, 0U, true, true, 1234, UINT32_MAX - 10U,
                    TL_DS18B20_STATUS_OK);
    tl_telemetry_snapshot_capture(&first, &model, 2989U);
    assert(first.channels[0].fresh);
    tl_telemetry_snapshot_capture(&first, &model, 2990U);
    assert(!first.channels[0].fresh);

    set_measurement(&model, 3U, true, false, 999, 1U,
                    TL_DS18B20_STATUS_SCRATCHPAD_CRC_ERROR);
    set_measurement(&model, 4U, false, true, 999, 1U, TL_DS18B20_STATUS_NOT_PRESENT);
    tl_telemetry_snapshot_capture(&first, &model, 2U);
    assert_invalid(&first.channels[3], 3U);
    assert(first.channels[3].last_error == TL_DS18B20_STATUS_SCRATCHPAD_CRC_ERROR);
    assert_invalid(&first.channels[4], 4U);
    assert(first.channels[4].last_error == TL_DS18B20_STATUS_NOT_PRESENT);

    /* A temporarily absent sensor does not retain a usable value.  Once it
       returns, a new successful reading is required before publication. */
    set_measurement(&model, 4U, true, true, 1111, 10U, TL_DS18B20_STATUS_OK);
    tl_telemetry_snapshot_capture(&first, &model, 11U);
    assert(first.channels[4].valid && first.channels[4].temperature_x100 == 1111);
    set_measurement(&model, 4U, false, false, 1111, 10U,
                    TL_DS18B20_STATUS_NOT_PRESENT);
    tl_telemetry_snapshot_capture(&first, &model, 12U);
    assert_invalid(&first.channels[4], 4U);
    set_measurement(&model, 4U, true, false, 1111, 10U, TL_DS18B20_STATUS_NONE);
    tl_telemetry_snapshot_capture(&first, &model, 13U);
    assert_invalid(&first.channels[4], 4U);
    set_measurement(&model, 4U, true, true, 2222, 14U, TL_DS18B20_STATUS_OK);
    tl_telemetry_snapshot_capture(&first, &model, 14U);
    assert(first.channels[4].valid && first.channels[4].fresh);
    assert(first.channels[4].temperature_x100 == 2222);

    /* A conversion may clear measurement_valid while the last CRC-verified
       sample remains fresh.  Snapshot validity deliberately uses the retained
       has_valid_measurement state. */
    set_measurement(&model, 5U, true, true, 2222, 500U,
                    TL_DS18B20_STATUS_SCRATCHPAD_CRC_ERROR);
    model.measurement[5].valid = false;
    tl_telemetry_snapshot_capture(&first, &model, 600U);
    assert(first.channels[5].valid && first.channels[5].fresh);
    assert(first.channels[5].last_error == TL_DS18B20_STATUS_SCRATCHPAD_CRC_ERROR);

    tl_channel_begin_draft(&model);
    assert(tl_channel_draft_set_enabled(&model, 6U, false) == TL_CHANNEL_RESULT_OK);
    tl_telemetry_snapshot_capture(&first, &model, 600U);
    assert(first.channels[6].enabled && first.channels[6].valid);
    assert(tl_channel_apply_draft(&model) == TL_CHANNEL_RESULT_OK);
    tl_telemetry_snapshot_capture(&first, &model, 600U);
    assert(!first.channels[6].enabled);
    assert_invalid(&first.channels[6], 6U);

    /* Replacing or removing a committed ROM clears the source measurement
       synchronously.  A snapshot can therefore never relabel an old value as
       belonging to the new ROM. */
    set_measurement(&model, 7U, true, true, 3456, 600U, TL_DS18B20_STATUS_OK);
    tl_channel_begin_draft(&model);
    { TlDs18b20Rom replacement = make_rom(80U);
      assert(tl_channel_draft_assign(&model, 7U, &replacement, true) == TL_CHANNEL_RESULT_OK);
      assert(tl_channel_apply_draft(&model) == TL_CHANNEL_RESULT_OK); }
    tl_telemetry_snapshot_capture(&first, &model, 600U);
    assert_invalid(&first.channels[7], 7U);
    assert(first.channels[7].bound);
    tl_channel_begin_draft(&model);
    assert(tl_channel_draft_remove(&model, 8U) == TL_CHANNEL_RESULT_OK);
    assert(tl_channel_apply_draft(&model) == TL_CHANNEL_RESULT_OK);
    tl_telemetry_snapshot_capture(&first, &model, 600U);
    assert(!first.channels[8].bound);
    assert_invalid(&first.channels[8], 8U);

    model_before = model;
    tl_telemetry_snapshot_capture(&first, &model, 700U);
    assert(memcmp(&model, &model_before, sizeof(model)) == 0);
    model.measurement[9].temperature_x100 = -1234;
    tl_telemetry_snapshot_capture(&second, &model, 701U);
    assert(first.captured_at_ms == 700U);
    assert(first.channels[9].temperature_x100 != second.channels[9].temperature_x100);
    assert(second.captured_at_ms == 701U);

    return 0;
}
