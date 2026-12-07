#include "rtc_fake.h"
#include "utc_runtime.h"

#include <stdio.h>
#include <string.h>

#define CHECK(value) do { if (!(value)) { \
    printf("check failed at %s:%d: %s\n", __FILE__, __LINE__, #value); return 1; \
} } while (0)

typedef struct {
    uint32_t now_ms;
} FakeTick;

static uint32_t fake_tick_now(void *context) {
    return ((FakeTick *)context)->now_ms;
}

static bool fake_set_unix(TlRtcFake *fake, uint32_t unix_seconds) {
    return tl_rtc_calendar_from_unix_seconds(unix_seconds, &fake->calendar);
}

static void fake_set_logger_metadata(TlRtcFake *fake, uint32_t unix_seconds) {
    TlRtcTrustMetadata metadata;
    tl_rtc_trust_metadata_prepare(&metadata, unix_seconds);
    fake->backup[0] = metadata.marker;
    fake->backup[1] = metadata.set_unix_seconds;
    fake->backup[2] = metadata.crc32;
}

static void start_runtime(TlRtcFake *fake, TlRtcAdapter *adapter,
                          TlUtcRuntime *runtime, FakeTick *tick) {
    TlRtcAdapterOps ops = tl_rtc_fake_ops(fake);
    tl_rtc_adapter_init(adapter, &ops);
    tl_utc_runtime_init(runtime, adapter, fake_tick_now, tick);
}

static int test_legacy_and_empty_boot_are_observational(void) {
    TlRtcFake fake;
    TlRtcAdapter adapter;
    TlUtcRuntime runtime;
    FakeTick tick = {0U};
    TlRtcCalendar calendar;
    uint32_t backup[3];
    uint32_t measurement_cycles = 0U;

    tl_rtc_fake_init(&fake);
    fake.calendar.hour = 3U;
    fake.backup[0] = UINT32_C(0x52544301); /* RC-F4 marker. */
    fake.backup[1] = 12U;
    fake.backup[2] = 34U;
    calendar = fake.calendar;
    memcpy(backup, fake.backup, sizeof(backup));
    start_runtime(&fake, &adapter, &runtime, &tick);
    CHECK(runtime.initialized);
    CHECK(runtime.service.trust.state == TL_RTC_TRUST_UNTRUSTED);
    CHECK(memcmp(&calendar, &fake.calendar, sizeof(calendar)) == 0);
    CHECK(memcmp(backup, fake.backup, sizeof(backup)) == 0);
    CHECK(fake.write_count == 0U && fake.calendar_write_count == 0U &&
          fake.backup_access_count == 0U && fake.empty_domain_initializations == 0U);

    /* Failed UTC observation must not monopolise an unrelated measurement loop. */
    for (uint32_t now_ms = 0U; now_ms <= 1000U; now_ms += 100U) {
        tick.now_ms = now_ms;
        ++measurement_cycles;
        tl_utc_runtime_poll(&runtime);
    }
    CHECK(measurement_cycles == 11U && runtime.poll_count == 2U);
    CHECK(fake.write_count == 0U && fake.calendar_write_count == 0U &&
          fake.backup_access_count == 0U && fake.empty_domain_initializations == 0U);

    tl_rtc_fake_init(&fake);
    tick.now_ms = 0U;
    start_runtime(&fake, &adapter, &runtime, &tick);
    CHECK(runtime.service.trust.state == TL_RTC_TRUST_UNTRUSTED);
    CHECK(fake.write_count == 0U && fake.calendar_write_count == 0U &&
          fake.backup_access_count == 0U && fake.empty_domain_initializations == 0U);
    return 0;
}

static int test_unavailable_rtc_never_initializes_domain(void) {
    TlRtcFake fake;
    TlRtcAdapter adapter;
    TlUtcRuntime runtime;
    FakeTick tick = {0U};
    TlUtcTimeServiceDiagnostics diagnostics;

    tl_rtc_fake_init(&fake);
    fake.bdcr.clock_source = TL_RTC_CLOCK_SOURCE_NONE;
    fake.bdcr.lse_ready = false;
    fake.bdcr.rtc_enabled = false;
    start_runtime(&fake, &adapter, &runtime, &tick);
    tl_utc_time_service_get_diagnostics(&runtime.service, &diagnostics);
    CHECK(diagnostics.adapter_status == TL_RTC_ADAPTER_CLOCK_SOURCE_CONFLICT);
    CHECK(runtime.service.trust.state == TL_RTC_TRUST_FAULT);
    CHECK(fake.empty_domain_initializations == 0U && fake.backup_access_count == 0U &&
          fake.write_count == 0U && fake.calendar_write_count == 0U);

    tl_rtc_fake_init(&fake);
    fake.bdcr.clock_source = TL_RTC_CLOCK_SOURCE_LSI;
    start_runtime(&fake, &adapter, &runtime, &tick);
    CHECK(runtime.service.rtc.status == TL_RTC_ADAPTER_CLOCK_SOURCE_CONFLICT);

    tl_rtc_fake_init(&fake);
    fake.bdcr.lse_ready = false;
    start_runtime(&fake, &adapter, &runtime, &tick);
    CHECK(runtime.service.rtc.status == TL_RTC_ADAPTER_LSE_NOT_READY);
    CHECK(fake.empty_domain_initializations == 0U && fake.backup_access_count == 0U &&
          fake.write_count == 0U && fake.calendar_write_count == 0U);
    return 0;
}

static int test_verification_anchor_and_trust_loss(void) {
    TlRtcFake fake;
    TlRtcAdapter adapter;
    TlUtcRuntime runtime;
    TlUtcRuntimeDiagnostics diagnostics;
    FakeTick tick = {0U};
    uint32_t base = UINT32_C(1735689600);
    uint32_t utc;

    tl_rtc_fake_init(&fake);
    CHECK(fake_set_unix(&fake, base));
    fake_set_logger_metadata(&fake, base);
    start_runtime(&fake, &adapter, &runtime, &tick);
    CHECK(runtime.service.trust.state == TL_RTC_TRUST_VERIFYING);
    tick.now_ms = 499U;
    tl_utc_runtime_poll(&runtime);
    CHECK(runtime.poll_count == 0U);
    CHECK(fake_set_unix(&fake, base + 1U));
    tick.now_ms = 1200U;
    tl_utc_runtime_poll(&runtime);
    CHECK(tl_utc_time_service_is_trusted(&runtime.service));
    CHECK(tl_utc_time_service_lookup(&runtime.service, 1700U, &utc) &&
          utc == base + 1U);
    CHECK(runtime.poll_count == 1U);

    /* The second does not advance for a full trust timeout. */
    tick.now_ms = 3400U;
    tl_utc_runtime_poll(&runtime);
    CHECK(runtime.service.trust.state == TL_RTC_TRUST_UNTRUSTED);
    CHECK(!runtime.service.anchor.trusted);
    CHECK(!tl_utc_time_service_lookup(&runtime.service, 3400U, &utc));
    tl_utc_runtime_get_diagnostics(&runtime, &diagnostics);
    CHECK(diagnostics.time.reason == TL_UTC_TIME_SERVICE_REASON_RTC_TRUST_LOST &&
          diagnostics.poll_count == 2U);
    CHECK(fake.write_count == 0U && fake.calendar_write_count == 0U &&
          fake.backup_access_count == 0U && fake.empty_domain_initializations == 0U);
    return 0;
}

static int test_read_failure_is_fail_safe(void) {
    TlRtcFake fake;
    TlRtcAdapter adapter;
    TlUtcRuntime runtime;
    FakeTick tick = {0U};
    uint32_t base = UINT32_C(1735689600);

    tl_rtc_fake_init(&fake);
    CHECK(fake_set_unix(&fake, base));
    fake_set_logger_metadata(&fake, base);
    start_runtime(&fake, &adapter, &runtime, &tick);
    fake.fail_calendar_read = true;
    tick.now_ms = TL_UTC_RUNTIME_POLL_INTERVAL_MS;
    tl_utc_runtime_poll(&runtime);
    CHECK(runtime.service.trust.state == TL_RTC_TRUST_FAULT);
    CHECK(runtime.service.reason == TL_UTC_TIME_SERVICE_REASON_ADAPTER_ERROR);
    CHECK(fake.write_count == 0U && fake.calendar_write_count == 0U &&
          fake.backup_access_count == 0U && fake.empty_domain_initializations == 0U);
    return 0;
}

int main(void) {
    if (test_legacy_and_empty_boot_are_observational() != 0 ||
        test_unavailable_rtc_never_initializes_domain() != 0 ||
        test_verification_anchor_and_trust_loss() != 0 ||
        test_read_failure_is_fail_safe() != 0) return 1;
    puts("utc runtime: 4 observe-only integration scenario groups passed");
    return 0;
}
