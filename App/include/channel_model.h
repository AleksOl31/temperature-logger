#ifndef TL_CHANNEL_MODEL_H
#define TL_CHANNEL_MODEL_H

#include <stdbool.h>
#include <stddef.h>

enum { TL_LOGICAL_CHANNEL_COUNT = 10 };

typedef enum {
    TL_CHANNEL_DISABLED = 0,
    TL_CHANNEL_ENABLED = 1,
} tl_channel_state;

bool tl_channel_index_is_valid(size_t index);
tl_channel_state tl_channel_state_get(size_t index);
bool tl_channel_state_set(size_t index, tl_channel_state state);

#endif
