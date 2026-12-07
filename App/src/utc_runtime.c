#include "utc_runtime.h"

#include <string.h>

static bool tl_utc_runtime_poll_due(const TlUtcRuntime *runtime,
                                    uint32_t now_ms) {
    return (uint32_t)(now_ms - runtime->last_poll_ms) >=
           TL_UTC_RUNTIME_POLL_INTERVAL_MS;
}

void tl_utc_runtime_init(TlUtcRuntime *runtime, TlRtcAdapter *adapter,
                         TlUtcRuntimeMonotonicNow monotonic_now,
                         void *context) {
    uint32_t before_ms;
    uint32_t after_ms;

    if (runtime == NULL) return;
    memset(runtime, 0, sizeof(*runtime));
    runtime->monotonic_now = monotonic_now;
    runtime->context = context;
    if (adapter == NULL || monotonic_now == NULL) return;

    before_ms = monotonic_now(context);
    after_ms = monotonic_now(context);
    tl_utc_time_service_init(&runtime->service, adapter, before_ms, after_ms);
    runtime->last_poll_ms = after_ms;
    runtime->initialized = true;
}

void tl_utc_runtime_poll(TlUtcRuntime *runtime) {
    uint32_t before_ms;
    uint32_t after_ms;

    if (runtime == NULL || !runtime->initialized ||
        runtime->monotonic_now == NULL) return;
    before_ms = runtime->monotonic_now(runtime->context);
    if (!tl_utc_runtime_poll_due(runtime, before_ms)) return;

    after_ms = runtime->monotonic_now(runtime->context);
    tl_utc_time_service_poll(&runtime->service, before_ms, after_ms);
    runtime->last_poll_ms = after_ms;
    ++runtime->poll_count;
}

void tl_utc_runtime_get_diagnostics(const TlUtcRuntime *runtime,
                                    TlUtcRuntimeDiagnostics *diagnostics) {
    if (diagnostics == NULL) return;
    memset(diagnostics, 0, sizeof(*diagnostics));
    if (runtime == NULL) return;
    tl_utc_time_service_get_diagnostics(&runtime->service, &diagnostics->time);
    diagnostics->poll_count = runtime->poll_count;
    diagnostics->initialized = runtime->initialized;
}
