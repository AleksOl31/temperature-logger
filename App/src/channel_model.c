#include "channel_model.h"

static tl_channel_state channel_states[TL_LOGICAL_CHANNEL_COUNT];

bool tl_channel_index_is_valid(const size_t index) {
    return index < TL_LOGICAL_CHANNEL_COUNT;
}

tl_channel_state tl_channel_state_get(const size_t index) {
    return tl_channel_index_is_valid(index) ? channel_states[index] : TL_CHANNEL_DISABLED;
}

bool tl_channel_state_set(const size_t index, const tl_channel_state state) {
    if (!tl_channel_index_is_valid(index) || (state != TL_CHANNEL_DISABLED && state != TL_CHANNEL_ENABLED)) {
        return false;
    }
    channel_states[index] = state;
    return true;
}
