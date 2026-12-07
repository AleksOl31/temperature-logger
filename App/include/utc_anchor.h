#ifndef TL_UTC_ANCHOR_H
#define TL_UTC_ANCHOR_H

#include <stdbool.h>
#include <stdint.h>

/* A new anchor must be taken at least once per seven days.  This keeps every
 * lookup unambiguous despite the 49.7-day wrap of HAL_GetTick(). */
enum { TL_UTC_ANCHOR_MAX_AGE_MS = UINT32_C(604800000) };

typedef struct {
    uint32_t unix_seconds;
    uint32_t monotonic_ms;
    uint32_t generation;
    bool trusted;
} TlUtcAnchor;

/* Future encoder input.  T1 defines the contract only; production packet
 * encoding of tag 0x20 is intentionally deferred. */
typedef struct {
    uint32_t unix_seconds;
    uint32_t cycle_id;
    bool trusted;
} TlTelemetryMeasurementTime;

void tl_utc_anchor_clear(TlUtcAnchor *anchor);
bool tl_utc_anchor_update(TlUtcAnchor *anchor, uint32_t unix_seconds,
                          uint32_t monotonic_ms, bool rtc_trusted);
bool tl_utc_anchor_to_unix_seconds(const TlUtcAnchor *anchor,
                                   uint32_t measurement_monotonic_ms,
                                   uint32_t *unix_seconds);

#endif /* TL_UTC_ANCHOR_H */
