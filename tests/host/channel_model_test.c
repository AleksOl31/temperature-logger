#include "channel_model.h"

#include <assert.h>

int main(void) {
    assert(TL_LOGICAL_CHANNEL_COUNT == 10);
    assert(tl_channel_index_is_valid(0));
    assert(tl_channel_index_is_valid(9));
    assert(!tl_channel_index_is_valid(10));
    assert(tl_channel_state_set(3, TL_CHANNEL_ENABLED));
    assert(tl_channel_state_get(3) == TL_CHANNEL_ENABLED);
    assert(!tl_channel_state_set(10, TL_CHANNEL_ENABLED));
    assert(TL_LOGICAL_CHANNEL_COUNT == 10);
    return 0;
}
