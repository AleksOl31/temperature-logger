#include "utc_time_service.h"

#include <string.h>

static bool tl_utc_time_service_interval_is_unambiguous(uint32_t before_ms,
                                                         uint32_t after_ms) {
    return (uint32_t)(after_ms - before_ms) < UINT32_C(0x80000000);
}

static uint32_t tl_utc_time_service_observation_ms(uint32_t before_ms,
                                                    uint32_t after_ms) {
    return before_ms + (uint32_t)(after_ms - before_ms) / 2U;
}

static void tl_utc_time_service_clear_anchor(TlUtcTimeService *service) {
    tl_utc_anchor_clear(&service->anchor);
}

static bool tl_utc_time_service_read(TlUtcTimeService *service,
                                     uint32_t before_ms, uint32_t after_ms,
                                     TlRtcTrustObservation *observation) {
    TlRtcAdapterStatus status;

    service->observation_before_ms = before_ms;
    service->observation_after_ms = after_ms;
    if (!tl_utc_time_service_interval_is_unambiguous(before_ms, after_ms)) {
        service->reason = TL_UTC_TIME_SERVICE_REASON_MONOTONIC_AMBIGUOUS;
        service->rtc.status = TL_RTC_ADAPTER_INVALID_ARGUMENT;
        return false;
    }
    status = tl_rtc_adapter_get_diagnostics_read_only(service->adapter,
                                                      &service->rtc);
    if (status != TL_RTC_ADAPTER_OK) {
        service->reason = TL_UTC_TIME_SERVICE_REASON_ADAPTER_ERROR;
        return false;
    }
    observation->clock_ready = true;
    observation->calendar_valid = true;
    observation->unix_seconds = service->rtc.unix_seconds;
    observation->monotonic_ms =
        tl_utc_time_service_observation_ms(before_ms, after_ms);
    return true;
}

static void tl_utc_time_service_fault(TlUtcTimeService *service,
                                      TlUtcTimeServiceReason reason) {
    service->trust.state = TL_RTC_TRUST_FAULT;
    service->reason = reason;
    tl_utc_time_service_clear_anchor(service);
}

void tl_utc_time_service_init(TlUtcTimeService *service, TlRtcAdapter *adapter,
                              uint32_t monotonic_before_ms,
                              uint32_t monotonic_after_ms) {
    TlRtcTrustObservation observation;

    if (service == NULL) return;
    memset(service, 0, sizeof(*service));
    service->adapter = adapter;
    service->reason = TL_UTC_TIME_SERVICE_REASON_NOT_INITIALIZED;
    service->trust.state = TL_RTC_TRUST_UNINITIALIZED;
    if (adapter == NULL) {
        tl_utc_time_service_fault(service, TL_UTC_TIME_SERVICE_REASON_ADAPTER_ERROR);
        return;
    }
    service->initialized = true;
    if (!tl_utc_time_service_read(service, monotonic_before_ms,
                                  monotonic_after_ms, &observation)) {
        tl_utc_time_service_fault(service, service->reason);
        return;
    }
    tl_rtc_trust_init(&service->trust,
                      service->rtc.metadata_valid ? &service->rtc.metadata : NULL,
                      &observation);
    if (service->trust.state == TL_RTC_TRUST_UNTRUSTED) {
        service->reason = TL_UTC_TIME_SERVICE_REASON_METADATA_UNTRUSTED;
    } else {
        service->reason = TL_UTC_TIME_SERVICE_REASON_NONE;
    }
}

void tl_utc_time_service_poll(TlUtcTimeService *service,
                              uint32_t monotonic_before_ms,
                              uint32_t monotonic_after_ms) {
    TlRtcTrustObservation observation;

    if (service == NULL || !service->initialized || service->adapter == NULL ||
        service->trust.state == TL_RTC_TRUST_UNINITIALIZED ||
        service->trust.state == TL_RTC_TRUST_UNTRUSTED ||
        service->trust.state == TL_RTC_TRUST_FAULT) return;
    if (!tl_utc_time_service_read(service, monotonic_before_ms,
                                  monotonic_after_ms, &observation)) {
        tl_utc_time_service_fault(service, service->reason);
        return;
    }
    tl_rtc_trust_poll(&service->trust, &observation);
    if (service->trust.state == TL_RTC_TRUST_VERIFYING) {
        /* Verification is deliberately non-blocking: retain that state until
         * the core observes its required forward RTC progress. */
        service->reason = TL_UTC_TIME_SERVICE_REASON_NONE;
        return;
    }
    if (!tl_rtc_trust_is_trusted(&service->trust)) {
        tl_utc_time_service_clear_anchor(service);
        service->reason = TL_UTC_TIME_SERVICE_REASON_RTC_TRUST_LOST;
        return;
    }
    if (!tl_utc_anchor_update(&service->anchor, observation.unix_seconds,
                              observation.monotonic_ms, true)) {
        tl_utc_time_service_fault(service, TL_UTC_TIME_SERVICE_REASON_RTC_TRUST_LOST);
        return;
    }
    service->reason = TL_UTC_TIME_SERVICE_REASON_NONE;
}

TlRtcAdapterStatus tl_utc_time_service_apply_setup(
    TlUtcTimeService *service, bool authorized, uint32_t unix_seconds,
    uint32_t monotonic_before_ms, uint32_t monotonic_after_ms) {
    TlRtcAdapterStatus status;
    uint32_t observation_ms;

    if (service == NULL || !service->initialized || service->adapter == NULL ||
        !tl_utc_time_service_interval_is_unambiguous(monotonic_before_ms,
                                                      monotonic_after_ms)) {
        return TL_RTC_ADAPTER_INVALID_ARGUMENT;
    }
    tl_utc_time_service_clear_anchor(service);
    service->trust.state = TL_RTC_TRUST_UNTRUSTED;
    service->observation_before_ms = monotonic_before_ms;
    service->observation_after_ms = monotonic_after_ms;
    observation_ms = tl_utc_time_service_observation_ms(monotonic_before_ms,
                                                         monotonic_after_ms);
    status = tl_rtc_adapter_set_utc(service->adapter, authorized, unix_seconds,
                                    observation_ms, &service->trust);
    service->rtc.status = status;
    if (status != TL_RTC_ADAPTER_OK) {
        service->reason = TL_UTC_TIME_SERVICE_REASON_SETUP_FAILED;
        service->trust.state = TL_RTC_TRUST_UNTRUSTED;
    } else {
        service->reason = TL_UTC_TIME_SERVICE_REASON_NONE;
    }
    return status;
}

void tl_utc_time_service_invalidate(TlUtcTimeService *service) {
    if (service == NULL) return;
    tl_utc_time_service_fault(service,
                              TL_UTC_TIME_SERVICE_REASON_MANUALLY_INVALIDATED);
}

bool tl_utc_time_service_lookup(const TlUtcTimeService *service,
                                uint32_t measurement_monotonic_ms,
                                uint32_t *unix_seconds) {
    if (unix_seconds != NULL) *unix_seconds = 0U;
    return service != NULL && tl_rtc_trust_is_trusted(&service->trust) &&
           tl_utc_anchor_to_unix_seconds(&service->anchor,
                                         measurement_monotonic_ms, unix_seconds);
}

bool tl_utc_time_service_is_trusted(const TlUtcTimeService *service) {
    return service != NULL && tl_rtc_trust_is_trusted(&service->trust);
}

void tl_utc_time_service_get_diagnostics(
    const TlUtcTimeService *service, TlUtcTimeServiceDiagnostics *diagnostics) {
    if (diagnostics == NULL) return;
    memset(diagnostics, 0, sizeof(*diagnostics));
    if (service == NULL) return;
    diagnostics->trust_state = service->trust.state;
    diagnostics->reason = service->reason;
    diagnostics->adapter_status = service->rtc.status;
    diagnostics->metadata = service->rtc.metadata;
    diagnostics->metadata_valid = service->rtc.metadata_valid;
    diagnostics->calendar = service->rtc.calendar;
    diagnostics->observed_unix_seconds = service->rtc.unix_seconds;
    diagnostics->observation_before_ms = service->observation_before_ms;
    diagnostics->observation_after_ms = service->observation_after_ms;
    diagnostics->anchor = service->anchor;
    diagnostics->initialized = service->initialized;
}
