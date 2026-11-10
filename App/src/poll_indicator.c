#include "poll_indicator.h"

#include <stddef.h>

static bool tl_poll_indicator_time_reached(uint32_t now_ms, uint32_t deadline_ms) {
    return (int32_t)(now_ms - deadline_ms) >= 0;
}

static void tl_poll_indicator_set(TlPollIndicator *indicator, bool on) {
    indicator->on = on;
    if (indicator->set_output != NULL) {
        indicator->set_output(indicator->context, on);
    }
}

void tl_poll_indicator_init(TlPollIndicator *indicator, bool enabled,
                            TlPollIndicatorOutput set_output, void *context) {
    if (indicator == NULL) {
        return;
    }
    indicator->set_output = set_output;
    indicator->context = context;
    indicator->off_deadline_ms = 0U;
    indicator->enabled = enabled;
    tl_poll_indicator_set(indicator, false);
}

void tl_poll_indicator_cycle_started(void *context, uint32_t now_ms) {
    TlPollIndicator *indicator = context;
    if (indicator == NULL || !indicator->enabled) {
        return;
    }
    tl_poll_indicator_set(indicator, true);
    indicator->off_deadline_ms = now_ms + TL_POLL_INDICATOR_PULSE_MS;
}

void tl_poll_indicator_poll(TlPollIndicator *indicator, uint32_t now_ms) {
    if (indicator != NULL && indicator->on &&
        tl_poll_indicator_time_reached(now_ms, indicator->off_deadline_ms)) {
        tl_poll_indicator_set(indicator, false);
    }
}

void tl_poll_indicator_stop(TlPollIndicator *indicator) {
    if (indicator != NULL) {
        tl_poll_indicator_set(indicator, false);
    }
}
