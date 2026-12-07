#ifndef TL_UTC_SETUP_SESSION_H
#define TL_UTC_SETUP_SESSION_H

#include "utc_runtime.h"
#include "utc_service.h"

#include <stdbool.h>
#include <stdint.h>

/* Foreground-only bridge between a complete service line and the existing
 * RTC transaction.  It deliberately owns no UART, HMI or GPIO state. */
typedef struct {
    TlUtcRuntime runtime;
    TlUtcService authorization;
    uint32_t setup_attempts;
    bool initialized;
} TlUtcSetupSession;

typedef struct {
    TlUtcServiceReply command;
    TlRtcAdapterStatus setup_status;
    TlUtcTimeServiceDiagnostics time;
    uint32_t authorization_remaining_ms;
    bool setup_attempted;
} TlUtcSetupSessionReply;

void tl_utc_setup_session_init(TlUtcSetupSession *session,
                               TlRtcAdapter *adapter,
                               TlUtcRuntimeMonotonicNow monotonic_now,
                               void *context, uint32_t nonce_seed);
void tl_utc_setup_session_poll(TlUtcSetupSession *session);
/* command must be one complete, NUL-terminated foreground line. */
void tl_utc_setup_session_handle(TlUtcSetupSession *session,
                                 const char *command,
                                 TlUtcSetupSessionReply *reply);
void tl_utc_setup_session_get_diagnostics(
    const TlUtcSetupSession *session, TlUtcRuntimeDiagnostics *diagnostics);

#endif /* TL_UTC_SETUP_SESSION_H */
