#ifndef TL_UTC_RUNTIME_H
#define TL_UTC_RUNTIME_H

#include "utc_time_service.h"

#include <stdbool.h>
#include <stdint.h>

enum {
    /* RTC is a one-second calendar.  Polling twice per second verifies
     * progress without adding a read to every foreground-loop iteration. */
    TL_UTC_RUNTIME_POLL_INTERVAL_MS = 500U
};

typedef uint32_t (*TlUtcRuntimeMonotonicNow)(void *context);

typedef struct {
    TlUtcTimeService service;
    TlUtcRuntimeMonotonicNow monotonic_now;
    void *context;
    uint32_t last_poll_ms;
    uint32_t poll_count;
    bool initialized;
} TlUtcRuntime;

typedef struct {
    TlUtcTimeServiceDiagnostics time;
    uint32_t poll_count;
    bool initialized;
} TlUtcRuntimeDiagnostics;

/* Observe-only lifecycle wrapper.  It never calls the UTC setup API and
 * therefore never writes RTC calendar, BDCR or backup registers. */
void tl_utc_runtime_init(TlUtcRuntime *runtime, TlRtcAdapter *adapter,
                         TlUtcRuntimeMonotonicNow monotonic_now,
                         void *context);
void tl_utc_runtime_poll(TlUtcRuntime *runtime);
void tl_utc_runtime_get_diagnostics(const TlUtcRuntime *runtime,
                                    TlUtcRuntimeDiagnostics *diagnostics);

#endif /* TL_UTC_RUNTIME_H */
