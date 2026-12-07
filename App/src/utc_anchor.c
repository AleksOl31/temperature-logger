#include "utc_anchor.h"

#include "rtc_trust_core.h"

#include <string.h>

void tl_utc_anchor_clear(TlUtcAnchor *anchor) {
    if (anchor != NULL) memset(anchor, 0, sizeof(*anchor));
}

bool tl_utc_anchor_update(TlUtcAnchor *anchor, uint32_t unix_seconds,
                          uint32_t monotonic_ms, bool rtc_trusted) {
    uint32_t next_generation;

    if (anchor == NULL || !rtc_trusted ||
        !tl_rtc_trust_unix_seconds_is_representable(unix_seconds)) {
        return false;
    }
    next_generation = anchor->generation + 1U;
    if (next_generation == 0U) next_generation = 1U;
    anchor->unix_seconds = unix_seconds;
    anchor->monotonic_ms = monotonic_ms;
    anchor->generation = next_generation;
    anchor->trusted = true;
    return true;
}

bool tl_utc_anchor_to_unix_seconds(const TlUtcAnchor *anchor,
                                   uint32_t measurement_monotonic_ms,
                                   uint32_t *unix_seconds) {
    uint32_t forward_ms;
    uint32_t seconds_delta;
    uint32_t converted;

    if (unix_seconds != NULL) *unix_seconds = 0U;
    if (anchor == NULL || unix_seconds == NULL || !anchor->trusted) return false;

    forward_ms = measurement_monotonic_ms - anchor->monotonic_ms;
    /* Exactly half the 32-bit range has no unique direction.  A complete
     * rollover is prevented operationally by the seven-day refresh limit. */
    if (forward_ms == UINT32_C(0x80000000)) return false;
    if (forward_ms < UINT32_C(0x80000000)) {
        if (forward_ms > TL_UTC_ANCHOR_MAX_AGE_MS) return false;
        seconds_delta = forward_ms / 1000U;
        if (anchor->unix_seconds > TL_RTC_TRUST_UNIX_MAX - seconds_delta) return false;
        converted = anchor->unix_seconds + seconds_delta;
    } else {
        uint32_t backward_ms = anchor->monotonic_ms - measurement_monotonic_ms;
        if (backward_ms > TL_UTC_ANCHOR_MAX_AGE_MS) return false;
        seconds_delta = (backward_ms + 999U) / 1000U;
        if (anchor->unix_seconds < TL_RTC_TRUST_UNIX_MIN + seconds_delta) return false;
        converted = anchor->unix_seconds - seconds_delta;
    }
    if (!tl_rtc_trust_unix_seconds_is_representable(converted)) return false;
    *unix_seconds = converted;
    return true;
}
