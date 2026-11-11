#include "nextion_snapshot_transfer.h"

#include <stdio.h>
#include <string.h>

enum {
    TL_SNAPSHOT_HEADER_STEPS = 3U,
    TL_SNAPSHOT_CHANNEL_FIELDS = 8U,
    TL_SNAPSHOT_SENSOR_FIELDS = 5U,
    TL_SNAPSHOT_CHANNEL_STEPS = TL_LOGICAL_CHANNEL_COUNT * TL_SNAPSHOT_CHANNEL_FIELDS,
    TL_SNAPSHOT_SENSOR_STEPS = TL_DS18B20_MAX_DEVICES * TL_SNAPSHOT_SENSOR_FIELDS,
    TL_SNAPSHOT_TOTAL_STEPS = TL_SNAPSHOT_HEADER_STEPS + TL_SNAPSHOT_CHANNEL_STEPS +
                              1U + TL_SNAPSHOT_SENSOR_STEPS + 2U
};

static void rom_hex(const TlDs18b20Rom *rom, char text[17]) {
    static const char hex[] = "0123456789ABCDEF";
    for (uint8_t i = 0U; i < TL_DS18B20_ROM_SIZE; ++i) {
        text[i * 2U] = hex[rom->bytes[i] >> 4U];
        text[i * 2U + 1U] = hex[rom->bytes[i] & 0x0FU];
    }
    text[16] = '\0';
}

static void temperature_text(char text[12], bool valid, int16_t temperature_x100) {
    int32_t tenths;
    bool negative;
    if (!valid) {
        (void)strcpy(text, "--.-");
        return;
    }
    tenths = temperature_x100;
    negative = tenths < 0;
    if (negative) tenths = -tenths;
    tenths = (tenths + 5) / 10;
    (void)snprintf(text, 12U, "%s%ld.%ld", negative ? "-" : "",
                   (long)(tenths / 10), (long)(tenths % 10));
}

static bool quote_text(char output[TL_NEXTION_SNAPSHOT_COMMAND_CAPACITY], const char *component,
                       const uint8_t *value, size_t length) {
    size_t at = 0U;
    int result = snprintf(output, TL_NEXTION_SNAPSHOT_COMMAND_CAPACITY, "%s.txt=\"", component);
    if (result < 0 || (size_t)result >= TL_NEXTION_SNAPSHOT_COMMAND_CAPACITY) return false;
    at = (size_t)result;
    for (size_t i = 0U; i < length; ++i) {
        uint8_t byte = value[i];
        if (byte == '\0') break;
        if (byte == '"' || byte == '\\') {
            if (at + 1U >= TL_NEXTION_SNAPSHOT_COMMAND_CAPACITY - 2U) return false;
            output[at++] = '\\';
        }
        if (byte < 0x20U || at + 1U >= TL_NEXTION_SNAPSHOT_COMMAND_CAPACITY - 1U) return false;
        output[at++] = (char)byte;
    }
    output[at++] = '"';
    output[at] = '\0';
    return true;
}

static bool number(char output[TL_NEXTION_SNAPSHOT_COMMAND_CAPACITY], const char *component,
                   uint32_t value) {
    int result = snprintf(output, TL_NEXTION_SNAPSHOT_COMMAND_CAPACITY, "%s.val=%lu", component,
                          (unsigned long)value);
    return result > 0 && (size_t)result < TL_NEXTION_SNAPSHOT_COMMAND_CAPACITY;
}

static bool text(char output[TL_NEXTION_SNAPSHOT_COMMAND_CAPACITY], const char *component,
                 const char *value) {
    return quote_text(output, component, (const uint8_t *)value, strlen(value));
}

void tl_nextion_snapshot_transfer_start(TlNextionSnapshotTransfer *transfer,
                                        const TlChannelSnapshot *snapshot,
                                        uint16_t request_id) {
    if (transfer == NULL) return;
    memset(transfer, 0, sizeof(*transfer));
    if (snapshot == NULL || request_id == 0U) {
        transfer->state = TL_NEXTION_SNAPSHOT_ABORTED;
        return;
    }
    transfer->snapshot = *snapshot;
    transfer->request_id = request_id;
    transfer->state = TL_NEXTION_SNAPSHOT_ACTIVE;
}

bool tl_nextion_snapshot_transfer_active(const TlNextionSnapshotTransfer *transfer) {
    return transfer != NULL && transfer->state == TL_NEXTION_SNAPSHOT_ACTIVE;
}

bool tl_nextion_snapshot_transfer_next(TlNextionSnapshotTransfer *t,
                                       char output[TL_NEXTION_SNAPSHOT_COMMAND_CAPACITY]) {
    uint16_t step;
    char component[24];
    char value[17];
    if (t == NULL || output == NULL || !tl_nextion_snapshot_transfer_active(t) || t->waiting_ack ||
        t->step >= TL_SNAPSHOT_TOTAL_STEPS) return false;
    step = t->step;
    if (step == 0U) {
        (void)number(output, "cfg.sync_id", t->request_id);
    } else if (step == 1U) {
        (void)number(output, "cfg.sync_begin", t->request_id);
    } else if (step == 2U) {
        (void)number(output, "cfg.sync_ready", 0U);
    } else if (step < TL_SNAPSHOT_HEADER_STEPS + TL_SNAPSHOT_CHANNEL_STEPS) {
        uint16_t index = step - TL_SNAPSHOT_HEADER_STEPS;
        uint8_t channel = (uint8_t)(index / TL_SNAPSHOT_CHANNEL_FIELDS);
        uint8_t field = (uint8_t)(index % TL_SNAPSHOT_CHANNEL_FIELDS);
        const TlChannelSnapshotRow *row = &t->snapshot.channels[channel];
        (void)snprintf(component, sizeof(component), "cfg.sc%02u_%s", (unsigned)(channel + 1U),
                       field == 0U ? "no" : field == 1U ? "name" : field == 2U ? "enabled" :
                       field == 3U ? "assigned" : field == 4U ? "rom" : field == 5U ? "state" :
                       field == 6U ? "temp" : "valid");
        if (field == 0U) (void)number(output, component, channel + 1U);
        else if (field == 1U) (void)quote_text(output, component, row->configuration.name,
                                                TL_CHANNEL_NAME_MAX_BYTES);
        else if (field == 2U) (void)number(output, component, row->configuration.enabled ? 1U : 0U);
        else if (field == 3U) (void)number(output, component, row->configuration.assigned ? 1U : 0U);
        else if (field == 4U) { if (row->configuration.assigned) rom_hex(&row->configuration.rom, value); else value[0] = '\0'; (void)text(output, component, value); }
        else if (field == 5U) (void)number(output, component, row->measurement.status);
        else if (field == 6U) { temperature_text(value, row->measurement.has_valid_measurement && row->measurement.fresh, row->measurement.temperature_x100); (void)text(output, component, value); }
        else (void)number(output, component, row->measurement.has_valid_measurement && row->measurement.fresh ? 1U : 0U);
    } else if (step == TL_SNAPSHOT_HEADER_STEPS + TL_SNAPSHOT_CHANNEL_STEPS) {
        (void)number(output, "cfg.sync_sensors", t->snapshot.sensor_count);
    } else if (step < TL_SNAPSHOT_HEADER_STEPS + TL_SNAPSHOT_CHANNEL_STEPS + 1U +
                      TL_SNAPSHOT_SENSOR_STEPS) {
        uint16_t index = step - (TL_SNAPSHOT_HEADER_STEPS + TL_SNAPSHOT_CHANNEL_STEPS + 1U);
        uint8_t sensor = (uint8_t)(index / TL_SNAPSHOT_SENSOR_FIELDS);
        uint8_t field = (uint8_t)(index % TL_SNAPSHOT_SENSOR_FIELDS);
        const TlPhysicalSensorSnapshot *row = &t->snapshot.sensors[sensor];
        bool occupied = sensor < t->snapshot.sensor_count;
        (void)snprintf(component, sizeof(component), "cfg.sd%02u_%s", (unsigned)(sensor + 1U),
                       field == 0U ? "rom" : field == 1U ? "temp" : field == 2U ? "fresh" :
                       field == 3U ? "present" : "channel");
        if (field == 0U) { if (occupied) rom_hex(&row->rom, value); else value[0] = '\0'; (void)text(output, component, value); }
        else if (field == 1U) { temperature_text(value, occupied && row->fresh, row->temperature_x100); (void)text(output, component, value); }
        else if (field == 2U) (void)number(output, component, occupied && row->fresh ? 1U : 0U);
        else if (field == 3U) (void)number(output, component, occupied && row->present ? 1U : 0U);
        else (void)number(output, component, occupied && row->assigned ? row->channel + 1U : 0U);
    } else if (step == TL_SNAPSHOT_TOTAL_STEPS - 2U) {
        (void)number(output, "cfg.sync_gen", t->snapshot.generation);
    } else {
        (void)number(output, "cfg.sync_ready", t->request_id);
    }
    t->waiting_ack = true;
    return true;
}

void tl_nextion_snapshot_transfer_ack(TlNextionSnapshotTransfer *transfer) {
    if (transfer == NULL || !tl_nextion_snapshot_transfer_active(transfer) || !transfer->waiting_ack) return;
    transfer->waiting_ack = false;
    ++transfer->step;
    if (transfer->step == TL_SNAPSHOT_TOTAL_STEPS) transfer->state = TL_NEXTION_SNAPSHOT_COMPLETE;
}

void tl_nextion_snapshot_transfer_abort(TlNextionSnapshotTransfer *transfer) {
    if (transfer != NULL && tl_nextion_snapshot_transfer_active(transfer)) {
        transfer->waiting_ack = false;
        transfer->state = TL_NEXTION_SNAPSHOT_ABORTED;
    }
}
