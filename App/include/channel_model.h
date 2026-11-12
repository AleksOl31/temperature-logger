#ifndef TL_CHANNEL_MODEL_H
#define TL_CHANNEL_MODEL_H

#include "ds18b20.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { TL_LOGICAL_CHANNEL_COUNT = 10U, TL_CHANNEL_NAME_MAX_BYTES = 14U,
       TL_CHANNEL_FRESHNESS_MS = 3000U };

typedef enum { TL_CHANNEL_DISABLED, TL_CHANNEL_UNASSIGNED, TL_CHANNEL_ABSENT,
               TL_CHANNEL_INVALID, TL_CHANNEL_STALE, TL_CHANNEL_OK } TlChannelStatus;

typedef struct {
    uint8_t name[TL_CHANNEL_NAME_MAX_BYTES + 1U];
    bool enabled;
    bool assigned;
    TlDs18b20Rom rom;
} TlChannelConfiguration;

typedef struct {
    bool present, valid, fresh, has_valid_measurement;
    int16_t temperature_x100;
    uint32_t measurement_timestamp_ms;
    TlDs18b20Status diagnostic_error;
    TlChannelStatus status;
} TlChannelMeasurement;

typedef enum { TL_CHANNEL_RESULT_OK, TL_CHANNEL_RESULT_INVALID_ARGUMENT,
               TL_CHANNEL_RESULT_DRAFT_INACTIVE, TL_CHANNEL_RESULT_INVALID_ROM,
               TL_CHANNEL_RESULT_DUPLICATE_ROM, TL_CHANNEL_RESULT_ALREADY_ASSIGNED,
               TL_CHANNEL_RESULT_UNASSIGNED } TlChannelResult;

typedef struct {
    TlChannelConfiguration committed[TL_LOGICAL_CHANNEL_COUNT];
    TlChannelConfiguration draft[TL_LOGICAL_CHANNEL_COUNT];
    TlChannelMeasurement measurement[TL_LOGICAL_CHANNEL_COUNT];
    bool draft_active;
} TlChannelModel;

void tl_channel_model_init(TlChannelModel *model);
bool tl_channel_index_is_valid(size_t index);
const TlChannelConfiguration *tl_channel_committed(const TlChannelModel *model, uint8_t channel);
const TlChannelConfiguration *tl_channel_draft(const TlChannelModel *model, uint8_t channel);
const TlChannelMeasurement *tl_channel_measurement(const TlChannelModel *model, uint8_t channel);
void tl_channel_begin_draft(TlChannelModel *model);
void tl_channel_cancel_draft(TlChannelModel *model);
TlChannelResult tl_channel_draft_set_name(TlChannelModel *model, uint8_t channel,
                                          const uint8_t *name, size_t length);
TlChannelResult tl_channel_draft_set_enabled(TlChannelModel *model, uint8_t channel, bool enabled);
TlChannelResult tl_channel_draft_assign(TlChannelModel *model, uint8_t channel,
                                        const TlDs18b20Rom *rom, bool replace);
TlChannelResult tl_channel_draft_remove(TlChannelModel *model, uint8_t channel);
TlChannelResult tl_channel_apply_draft(TlChannelModel *model);
TlChannelResult tl_channel_validate_configuration(
    const TlChannelConfiguration configuration[TL_LOGICAL_CHANNEL_COUNT]);
void tl_channel_refresh_measurements(TlChannelModel *model, const TlDs18b20Service *service,
                                     uint32_t now_ms);

#endif
