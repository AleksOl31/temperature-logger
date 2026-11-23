#include "channel_model.h"

#include <string.h>

static bool rom_equal(const TlDs18b20Rom *a, const TlDs18b20Rom *b) {
    return memcmp(a->bytes, b->bytes, TL_DS18B20_ROM_SIZE) == 0;
}

static bool binding_changed(const TlChannelConfiguration *before,
                            const TlChannelConfiguration *after) {
    return before->assigned != after->assigned ||
           (before->assigned && !rom_equal(&before->rom, &after->rom));
}

static void clear_measurement_for_configuration(TlChannelMeasurement *measurement,
                                                const TlChannelConfiguration *configuration) {
    memset(measurement, 0, sizeof(*measurement));
    measurement->status = !configuration->enabled ? TL_CHANNEL_DISABLED :
                          !configuration->assigned ? TL_CHANNEL_UNASSIGNED :
                                                     TL_CHANNEL_INVALID;
}

bool tl_channel_index_is_valid(size_t index) { return index < TL_LOGICAL_CHANNEL_COUNT; }

static bool draft_has_rom(const TlChannelModel *model, uint8_t skip, const TlDs18b20Rom *rom) {
    for (uint8_t i = 0U; i < TL_LOGICAL_CHANNEL_COUNT; ++i) {
        if (i != skip && model->draft[i].assigned && rom_equal(&model->draft[i].rom, rom)) return true;
    }
    return false;
}

TlChannelResult tl_channel_validate_configuration(
    const TlChannelConfiguration table[TL_LOGICAL_CHANNEL_COUNT]) {
    for (uint8_t i = 0U; i < TL_LOGICAL_CHANNEL_COUNT; ++i) {
        if (!table[i].assigned) continue;
        if (!tl_ds18b20_rom_is_valid(&table[i].rom)) return TL_CHANNEL_RESULT_INVALID_ROM;
        for (uint8_t j = (uint8_t)(i + 1U); j < TL_LOGICAL_CHANNEL_COUNT; ++j) {
            if (table[j].assigned && rom_equal(&table[i].rom, &table[j].rom)) return TL_CHANNEL_RESULT_DUPLICATE_ROM;
        }
    }
    return TL_CHANNEL_RESULT_OK;
}

void tl_channel_model_init(TlChannelModel *model) {
    if (model == NULL) return;
    memset(model, 0, sizeof(*model));
    for (uint8_t i = 0U; i < TL_LOGICAL_CHANNEL_COUNT; ++i) {
        model->committed[i].enabled = true;
        model->draft[i].enabled = true;
        model->measurement[i].status = TL_CHANNEL_UNASSIGNED;
    }
}

const TlChannelConfiguration *tl_channel_committed(const TlChannelModel *model, uint8_t channel) {
    return model != NULL && tl_channel_index_is_valid(channel) ? &model->committed[channel] : NULL;
}
const TlChannelConfiguration *tl_channel_draft(const TlChannelModel *model, uint8_t channel) {
    return model != NULL && model->draft_active && tl_channel_index_is_valid(channel) ? &model->draft[channel] : NULL;
}
const TlChannelMeasurement *tl_channel_measurement(const TlChannelModel *model, uint8_t channel) {
    return model != NULL && tl_channel_index_is_valid(channel) ? &model->measurement[channel] : NULL;
}
void tl_channel_begin_draft(TlChannelModel *model) {
    if (model != NULL) { memcpy(model->draft, model->committed, sizeof(model->draft)); model->draft_active = true; }
}
void tl_channel_cancel_draft(TlChannelModel *model) {
    if (model != NULL) { memcpy(model->draft, model->committed, sizeof(model->draft)); model->draft_active = false; }
}

TlChannelResult tl_channel_draft_set_name(TlChannelModel *model, uint8_t channel,
                                          const uint8_t *name, size_t length) {
    if (model == NULL || !tl_channel_index_is_valid(channel) || name == NULL || length == 0U || length > TL_CHANNEL_NAME_MAX_BYTES) return TL_CHANNEL_RESULT_INVALID_ARGUMENT;
    if (!model->draft_active) return TL_CHANNEL_RESULT_DRAFT_INACTIVE;
    memcpy(model->draft[channel].name, name, length); model->draft[channel].name[length] = '\0';
    return TL_CHANNEL_RESULT_OK;
}
TlChannelResult tl_channel_draft_set_enabled(TlChannelModel *model, uint8_t channel, bool enabled) {
    if (model == NULL || !tl_channel_index_is_valid(channel)) return TL_CHANNEL_RESULT_INVALID_ARGUMENT;
    if (!model->draft_active) return TL_CHANNEL_RESULT_DRAFT_INACTIVE;
    model->draft[channel].enabled = enabled; return TL_CHANNEL_RESULT_OK;
}
TlChannelResult tl_channel_draft_assign(TlChannelModel *model, uint8_t channel,
                                        const TlDs18b20Rom *rom, bool replace) {
    if (model == NULL || !tl_channel_index_is_valid(channel) || rom == NULL) return TL_CHANNEL_RESULT_INVALID_ARGUMENT;
    if (!model->draft_active) return TL_CHANNEL_RESULT_DRAFT_INACTIVE;
    if (!tl_ds18b20_rom_is_valid(rom)) return TL_CHANNEL_RESULT_INVALID_ROM;
    if (model->draft[channel].assigned && !replace) return TL_CHANNEL_RESULT_ALREADY_ASSIGNED;
    if (draft_has_rom(model, channel, rom)) return TL_CHANNEL_RESULT_DUPLICATE_ROM;
    model->draft[channel].assigned = true; model->draft[channel].rom = *rom; return TL_CHANNEL_RESULT_OK;
}
TlChannelResult tl_channel_draft_remove(TlChannelModel *model, uint8_t channel) {
    if (model == NULL || !tl_channel_index_is_valid(channel)) return TL_CHANNEL_RESULT_INVALID_ARGUMENT;
    if (!model->draft_active) return TL_CHANNEL_RESULT_DRAFT_INACTIVE;
    if (!model->draft[channel].assigned) return TL_CHANNEL_RESULT_UNASSIGNED;
    model->draft[channel].assigned = false; memset(&model->draft[channel].rom, 0, sizeof(model->draft[channel].rom)); return TL_CHANNEL_RESULT_OK;
}
TlChannelResult tl_channel_apply_draft(TlChannelModel *model) {
    TlChannelResult result;
    if (model == NULL) return TL_CHANNEL_RESULT_INVALID_ARGUMENT;
    if (!model->draft_active) return TL_CHANNEL_RESULT_DRAFT_INACTIVE;
    result = tl_channel_validate_configuration(model->draft);
    if (result == TL_CHANNEL_RESULT_OK) {
        for (uint8_t i = 0U; i < TL_LOGICAL_CHANNEL_COUNT; ++i) {
            if (binding_changed(&model->committed[i], &model->draft[i])) {
                /* A measurement is meaningful only for the ROM that produced it.
                   Clear it synchronously with a committed binding change, rather
                   than allowing a caller to observe an old temperature before the
                   next DS18B20 refresh. */
                clear_measurement_for_configuration(&model->measurement[i],
                                                    &model->draft[i]);
            }
        }
        memcpy(model->committed, model->draft, sizeof(model->committed));
        model->draft_active = false;
    }
    return result;
}
void tl_channel_refresh_measurements(TlChannelModel *model, const TlDs18b20Service *service, uint32_t now_ms) {
    if (model == NULL) return;
    for (uint8_t i = 0U; i < TL_LOGICAL_CHANNEL_COUNT; ++i) {
        const TlChannelConfiguration *c = &model->committed[i]; TlChannelMeasurement *m = &model->measurement[i]; TlDs18b20Device d;
        memset(m, 0, sizeof(*m));
        if (!c->enabled) { m->status = TL_CHANNEL_DISABLED; continue; }
        if (!c->assigned) { m->status = TL_CHANNEL_UNASSIGNED; continue; }
        if (!tl_ds18b20_find_device(service, &c->rom, &d) || !d.present) { m->diagnostic_error = TL_DS18B20_STATUS_NOT_PRESENT; m->status = TL_CHANNEL_ABSENT; continue; }
        m->present = true; m->valid = d.measurement_valid; m->has_valid_measurement = d.has_valid_measurement; m->temperature_x100 = d.temperature_x100; m->measurement_timestamp_ms = d.measurement_timestamp_ms; m->diagnostic_error = d.status;
        /* A new Search ROM / Convert T temporarily clears measurement_valid.
           Retain the last CRC-verified value until its freshness window ends,
           just as the diagnostic display does. */
        m->fresh = d.has_valid_measurement && (uint32_t)(now_ms - d.measurement_timestamp_ms) <= TL_CHANNEL_FRESHNESS_MS;
        m->status = !m->has_valid_measurement ? TL_CHANNEL_INVALID :
                    !m->fresh ? TL_CHANNEL_STALE : TL_CHANNEL_OK;
    }
}
