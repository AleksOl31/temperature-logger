#ifndef TL_UTC_TIME_SERVICE_H
#define TL_UTC_TIME_SERVICE_H

#include "rtc_adapter.h"
#include "utc_anchor.h"

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    TL_UTC_TIME_SERVICE_REASON_NONE = 0,
    TL_UTC_TIME_SERVICE_REASON_NOT_INITIALIZED,
    TL_UTC_TIME_SERVICE_REASON_ADAPTER_ERROR,
    TL_UTC_TIME_SERVICE_REASON_METADATA_UNTRUSTED,
    TL_UTC_TIME_SERVICE_REASON_MONOTONIC_AMBIGUOUS,
    TL_UTC_TIME_SERVICE_REASON_RTC_TRUST_LOST,
    TL_UTC_TIME_SERVICE_REASON_SETUP_FAILED,
    TL_UTC_TIME_SERVICE_REASON_MANUALLY_INVALIDATED
} TlUtcTimeServiceReason;

typedef struct {
    TlRtcAdapter *adapter;
    TlRtcTrustCore trust;
    TlUtcAnchor anchor;
    TlRtcAdapterDiagnostics rtc;
    TlUtcTimeServiceReason reason;
    uint32_t observation_before_ms;
    uint32_t observation_after_ms;
    bool initialized;
} TlUtcTimeService;

typedef struct {
    TlRtcTrustState trust_state;
    TlUtcTimeServiceReason reason;
    TlRtcAdapterStatus adapter_status;
    TlRtcTrustMetadata metadata;
    bool metadata_valid;
    TlRtcCalendar calendar;
    uint32_t observed_unix_seconds;
    uint32_t observation_before_ms;
    uint32_t observation_after_ms;
    TlUtcAnchor anchor;
    bool initialized;
} TlUtcTimeServiceDiagnostics;

/* The caller captures HAL_GetTick() immediately before and after the RTC
 * read.  Both functions are non-blocking; VERIFYING advances in poll(). */
void tl_utc_time_service_init(TlUtcTimeService *service, TlRtcAdapter *adapter,
                              uint32_t monotonic_before_ms,
                              uint32_t monotonic_after_ms);
void tl_utc_time_service_poll(TlUtcTimeService *service,
                              uint32_t monotonic_before_ms,
                              uint32_t monotonic_after_ms);

/* Consumes an already-authorized UTC,SET request.  The parser/nonce protocol
 * remains in utc_service; this API never reads a UART frame. */
TlRtcAdapterStatus tl_utc_time_service_apply_setup(
    TlUtcTimeService *service, bool authorized, uint32_t unix_seconds,
    uint32_t monotonic_before_ms, uint32_t monotonic_after_ms);
void tl_utc_time_service_invalidate(TlUtcTimeService *service);
bool tl_utc_time_service_lookup(const TlUtcTimeService *service,
                                uint32_t measurement_monotonic_ms,
                                uint32_t *unix_seconds);
bool tl_utc_time_service_is_trusted(const TlUtcTimeService *service);
void tl_utc_time_service_get_diagnostics(
    const TlUtcTimeService *service, TlUtcTimeServiceDiagnostics *diagnostics);

#endif /* TL_UTC_TIME_SERVICE_H */
