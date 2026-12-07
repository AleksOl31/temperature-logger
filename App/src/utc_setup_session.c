#include "utc_setup_session.h"

#include <string.h>

static uint32_t tl_utc_setup_session_remaining(const TlUtcSetupSession *session,
                                               uint32_t now_ms) {
    uint32_t remaining;
    if (session == NULL || !session->authorization.armed) return 0U;
    remaining = session->authorization.expires_ms - now_ms;
    return remaining < UINT32_C(0x80000000) ? remaining : 0U;
}

void tl_utc_setup_session_init(TlUtcSetupSession *session,
                               TlRtcAdapter *adapter,
                               TlUtcRuntimeMonotonicNow monotonic_now,
                               void *context, uint32_t nonce_seed) {
    if (session == NULL) return;
    memset(session, 0, sizeof(*session));
    if (adapter == NULL || monotonic_now == NULL) return;
    tl_utc_runtime_init(&session->runtime, adapter, monotonic_now, context);
    tl_utc_service_init(&session->authorization, nonce_seed);
    session->initialized = session->runtime.initialized;
}

void tl_utc_setup_session_poll(TlUtcSetupSession *session) {
    if (session == NULL || !session->initialized) return;
    tl_utc_runtime_poll(&session->runtime);
}

void tl_utc_setup_session_handle(TlUtcSetupSession *session,
                                 const char *command,
                                 TlUtcSetupSessionReply *reply) {
    uint32_t before_ms;
    uint32_t after_ms;

    if (reply == NULL) return;
    memset(reply, 0, sizeof(*reply));
    reply->setup_status = TL_RTC_ADAPTER_INVALID_ARGUMENT;
    if (session == NULL || !session->initialized ||
        session->runtime.monotonic_now == NULL) return;

    before_ms = session->runtime.monotonic_now(session->runtime.context);
    reply->command = tl_utc_service_handle(&session->authorization, command,
                                           before_ms);
    if (reply->command.code == TL_UTC_SERVICE_REPLY_SET_AUTHORIZED) {
        after_ms = session->runtime.monotonic_now(session->runtime.context);
        reply->setup_attempted = true;
        ++session->setup_attempts;
        reply->setup_status = tl_utc_time_service_apply_setup(
            &session->runtime.service, true, reply->command.unix_seconds,
            before_ms, after_ms);
    } else {
        reply->setup_status = TL_RTC_ADAPTER_NOT_AUTHORIZED;
    }
    tl_utc_time_service_get_diagnostics(&session->runtime.service, &reply->time);
    reply->authorization_remaining_ms =
        tl_utc_setup_session_remaining(session, before_ms);
}

void tl_utc_setup_session_get_diagnostics(
    const TlUtcSetupSession *session, TlUtcRuntimeDiagnostics *diagnostics) {
    if (diagnostics == NULL) return;
    if (session == NULL) {
        memset(diagnostics, 0, sizeof(*diagnostics));
        return;
    }
    tl_utc_runtime_get_diagnostics(&session->runtime, diagnostics);
}
