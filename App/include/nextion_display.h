#ifndef TL_NEXTION_DISPLAY_H
#define TL_NEXTION_DISPLAY_H

#include "ds18b20.h"
#include "channel_model.h"

#include <stdint.h>

enum { TL_NEXTION_DISPLAY_SLOTS = 10U, TL_NEXTION_STALE_MS = 3000U };

typedef enum {
    TL_NEXTION_SLOT_EMPTY,
    TL_NEXTION_SLOT_OK,
    TL_NEXTION_SLOT_ABSENT,
    TL_NEXTION_SLOT_ERROR,
    TL_NEXTION_SLOT_STALE,
    TL_NEXTION_SLOT_RANGE
} TlNextionSlotState;

typedef struct {
    TlDs18b20Rom rom;
    TlNextionSlotState state;
    char text[8];
} TlNextionDisplaySlot;

/* Produces diagnostic, ROM-sorted slots. It never creates a logical binding. */
void tl_nextion_build_display_slots(const TlDs18b20Service *service, uint32_t now_ms,
                                    TlNextionDisplaySlot slots[TL_NEXTION_DISPLAY_SLOTS]);

/* Produces one display value per persistent logical channel.  A channel is
   matched exclusively by its committed ROM ID; physical discovery order is
   intentionally irrelevant. */
void tl_nextion_build_channel_slots(const TlChannelModel *model,
                                    TlNextionDisplaySlot slots[TL_NEXTION_DISPLAY_SLOTS]);

#endif
