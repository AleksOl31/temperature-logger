#ifndef TL_POLL_INDICATOR_H
#define TL_POLL_INDICATOR_H

#include <stdbool.h>
#include <stdint.h>

enum { TL_POLL_INDICATOR_PULSE_MS = 100U };

typedef void (*TlPollIndicatorOutput)(void *context, bool on);

typedef struct {
    TlPollIndicatorOutput set_output;
    void *context;
    uint32_t off_deadline_ms;
    bool enabled;
    bool on;
} TlPollIndicator;

void tl_poll_indicator_init(TlPollIndicator *indicator, bool enabled,
                            TlPollIndicatorOutput set_output, void *context);
void tl_poll_indicator_cycle_started(void *context, uint32_t now_ms);
void tl_poll_indicator_poll(TlPollIndicator *indicator, uint32_t now_ms);
void tl_poll_indicator_stop(TlPollIndicator *indicator);

#endif /* TL_POLL_INDICATOR_H */
