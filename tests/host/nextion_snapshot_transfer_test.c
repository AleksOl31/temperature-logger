#include "channel_snapshot.h"
#include "nextion_protocol.h"
#include "nextion_snapshot_transfer.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static TlDs18b20Rom make_rom(uint8_t serial) {
    TlDs18b20Rom rom = {{0}};
    rom.bytes[0] = 0x28U;
    for (uint8_t i = 1U; i < 7U; ++i) rom.bytes[i] = (uint8_t)(serial + i);
    rom.bytes[7] = tl_ds18b20_crc8(rom.bytes, 7U);
    return rom;
}

static void configure_channel(TlChannelModel *model, uint8_t channel, const uint8_t *name,
                              size_t name_length, const TlDs18b20Rom *rom, bool enabled) {
    assert(tl_channel_draft_set_name(model, channel, name, name_length) == TL_CHANNEL_RESULT_OK);
    assert(tl_channel_draft_set_enabled(model, channel, enabled) == TL_CHANNEL_RESULT_OK);
    assert(tl_channel_draft_assign(model, channel, rom, false) == TL_CHANNEL_RESULT_OK);
}

static void run_transfer(TlNextionSnapshotTransfer *transfer, char *first, char *last,
                         unsigned *count) {
    char command[TL_NEXTION_SNAPSHOT_COMMAND_CAPACITY];
    *count = 0U;
    while (tl_nextion_snapshot_transfer_active(transfer)) {
        assert(tl_nextion_snapshot_transfer_next(transfer, command));
        if (*count == 0U) (void)strcpy(first, command);
        (void)strcpy(last, command);
        ++*count;
        tl_nextion_snapshot_transfer_ack(transfer);
    }
    assert(transfer->state == TL_NEXTION_SNAPSHOT_COMPLETE);
}

static void test_empty_and_complete(void) {
    TlChannelModel model;
    TlChannelSnapshot snapshot;
    TlNextionSnapshotTransfer transfer;
    char first[80], last[80];
    unsigned count;
    tl_channel_model_init(&model);
    tl_channel_snapshot_capture(&snapshot, &model, NULL, 11U, 5000U);
    assert(snapshot.sensor_count == 0U);
    tl_nextion_snapshot_transfer_start(&transfer, &snapshot, 7U);
    run_transfer(&transfer, first, last, &count);
    assert(strcmp(first, "cfg.sync_id.val=7") == 0);
    assert(strcmp(last, "cfg.sync_ready.val=7") == 0);
    assert(count == 136U);
}

static void test_full_sorted_frozen_snapshot(void) {
    TlChannelModel model;
    TlChannelModel before;
    TlDs18b20Service service = {0};
    TlChannelSnapshot snapshot;
    TlNextionSnapshotTransfer transfer;
    TlDs18b20Rom roms[TL_DS18B20_MAX_DEVICES];
    const uint8_t russian[] = {0xD2U, 0xC5U, 0xD1U, 0xD2U}; /* "тест" in ISO-8859-5 */
    char command[80];
    uint8_t seen = 0U;
    bool seen_generation = false;
    tl_channel_model_init(&model);
    tl_channel_begin_draft(&model);
    for (uint8_t i = 0U; i < TL_DS18B20_MAX_DEVICES; ++i) {
        uint8_t slot = (uint8_t)(TL_DS18B20_MAX_DEVICES - 1U - i);
        roms[i] = make_rom((uint8_t)(20U + i));
        service.devices[slot].registered = true;
        service.devices[slot].present = (i != 8U);
        service.devices[slot].has_valid_measurement = true;
        service.devices[slot].measurement_valid = true;
        service.devices[slot].measurement_timestamp_ms = i == 9U ? 1000U : 4900U;
        service.devices[slot].temperature_x100 = (int16_t)(-123 + (int16_t)i * 100);
        service.devices[slot].rom = roms[i];
        configure_channel(&model, i, russian, sizeof(russian), &roms[i], i != 3U);
    }
    assert(tl_channel_apply_draft(&model) == TL_CHANNEL_RESULT_OK);
    tl_channel_refresh_measurements(&model, &service, 5000U);
    before = model;
    tl_channel_snapshot_capture(&snapshot, &model, &service, 44U, 5000U);
    assert(memcmp(&before, &model, sizeof(model)) == 0);
    assert(snapshot.sensor_count == TL_DS18B20_MAX_DEVICES);
    for (uint8_t i = 1U; i < snapshot.sensor_count; ++i) {
        assert(memcmp(snapshot.sensors[i - 1U].rom.bytes, snapshot.sensors[i].rom.bytes,
                      TL_DS18B20_ROM_SIZE) < 0);
    }
    assert(!snapshot.sensors[9].fresh);
    assert(!snapshot.channels[3].configuration.enabled);
    assert(snapshot.channels[8].measurement.status == TL_CHANNEL_ABSENT);
    assert(snapshot.channels[9].measurement.status == TL_CHANNEL_STALE);
    /* The current conversion may be incomplete, but its last valid result
       remains fresh and visible in the frozen snapshot. */
    model.measurement[0].present = true;
    model.measurement[0].valid = false;
    model.measurement[0].has_valid_measurement = true;
    model.measurement[0].fresh = true;
    model.measurement[0].temperature_x100 = 1234;
    tl_channel_snapshot_capture(&snapshot, &model, &service, 45U, 5000U);
    assert(snapshot.channels[0].measurement.status == TL_CHANNEL_OK);
    tl_nextion_snapshot_transfer_start(&transfer, &snapshot, 23U);
    /* Source values may now change; serialisation must retain the captured bytes. */
    service.devices[0].temperature_x100 = 9999;
    model.committed[0].name[0] = 'X';
    while (tl_nextion_snapshot_transfer_active(&transfer)) {
        assert(tl_nextion_snapshot_transfer_next(&transfer, command));
        if (strstr(command, "sc01_name.txt=\"") != NULL) {
            assert((unsigned char)command[strlen("cfg.sc01_name.txt=\"")] == russian[0]);
            ++seen;
        }
        if (strcmp(command, "cfg.sync_gen.val=45") == 0) seen_generation = true;
        tl_nextion_snapshot_transfer_ack(&transfer);
    }
    assert(seen == 1U);
    assert(seen_generation);
}

static void test_abort_has_no_ready(void) {
    TlChannelModel model;
    TlChannelSnapshot snapshot;
    TlNextionSnapshotTransfer transfer;
    char command[80];
    tl_channel_model_init(&model);
    tl_channel_snapshot_capture(&snapshot, &model, NULL, 1U, 0U);
    tl_nextion_snapshot_transfer_start(&transfer, &snapshot, 9U);
    assert(tl_nextion_snapshot_transfer_next(&transfer, command));
    tl_nextion_snapshot_transfer_abort(&transfer);
    assert(transfer.state == TL_NEXTION_SNAPSHOT_ABORTED);
    assert(!tl_nextion_snapshot_transfer_next(&transfer, command));
}

static void test_full_transport_queue_aborts_without_ready(void) {
    TlChannelModel model;
    TlChannelSnapshot snapshot;
    TlNextionSnapshotTransfer transfer;
    TlNextionProtocol protocol;
    char command[80];
    tl_channel_model_init(&model);
    tl_channel_snapshot_capture(&snapshot, &model, NULL, 1U, 0U);
    tl_nextion_snapshot_transfer_start(&transfer, &snapshot, 12U);
    tl_nextion_init(&protocol, NULL, NULL);
    for (uint8_t i = 0U; i < TL_NEXTION_TX_CAPACITY; ++i) {
        assert(tl_nextion_queue_text(&protocol, "cfg.age.val=0"));
    }
    assert(tl_nextion_snapshot_transfer_next(&transfer, command));
    assert(!tl_nextion_queue_text(&protocol, command));
    tl_nextion_snapshot_transfer_abort(&transfer);
    assert(transfer.state == TL_NEXTION_SNAPSHOT_ABORTED);
    assert(strcmp(command, "cfg.sync_ready.val=12") != 0);
}

int main(void) {
    test_empty_and_complete();
    test_full_sorted_frozen_snapshot();
    test_abort_has_no_ready();
    test_full_transport_queue_aborts_without_ready();
    puts("PASS nextion snapshot transfer");
    return 0;
}
