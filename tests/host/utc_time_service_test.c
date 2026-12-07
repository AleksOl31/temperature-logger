#include "rtc_fake.h"
#include "utc_time_service.h"

#include <stdio.h>
#include <string.h>

#define CHECK(value) do { if (!(value)) { \
    printf("check failed at %s:%d: %s\n", __FILE__, __LINE__, #value); return 1; \
} } while (0)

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

static int test_rc_f4_metadata_is_observational(void) {
    TlRtcFake fake;
    TlRtcAdapter adapter;
    TlUtcTimeService service;
    TlRtcCalendar original;
    uint32_t backup[3];

    tl_rtc_fake_init(&fake);
    fake.calendar.hour = 3U; /* May be the RC-F4 local wall clock. */
    fake.backup[0] = UINT32_C(0x52544301);
    fake.backup[1] = 1U;
    fake.backup[2] = 2U;
    original = fake.calendar;
    memcpy(backup, fake.backup, sizeof(backup));
    {
        TlRtcAdapterOps ops = tl_rtc_fake_ops(&fake);
        tl_rtc_adapter_init(&adapter, &ops);
    }
    tl_utc_time_service_init(&service, &adapter, 100U, 101U);
    CHECK(service.trust.state == TL_RTC_TRUST_UNTRUSTED);
    CHECK(service.reason == TL_UTC_TIME_SERVICE_REASON_METADATA_UNTRUSTED);
    CHECK(fake.write_count == 0U);
    CHECK(memcmp(&fake.calendar, &original, sizeof(original)) == 0);
    CHECK(memcmp(fake.backup, backup, sizeof(backup)) == 0);
    return 0;
}

static int test_boot_paths_and_verification(void) {
    TlRtcFake fake;
    TlRtcAdapter adapter;
    TlUtcTimeService service;
    TlUtcTimeServiceDiagnostics diagnostics;
    TlRtcAdapterOps ops;
    uint32_t base = UINT32_C(1735689600);
    uint32_t utc;

    tl_rtc_fake_init(&fake);
    CHECK(fake_set_unix(&fake, base));
    ops = tl_rtc_fake_ops(&fake);
    tl_rtc_adapter_init(&adapter, &ops);
    tl_utc_time_service_init(&service, &adapter, 0U, 1U);
    CHECK(service.trust.state == TL_RTC_TRUST_UNTRUSTED);
    CHECK(fake.write_count == 0U);

    fake_set_logger_metadata(&fake, base);
    fake.backup[2] ^= UINT32_C(1); /* Torn or corrupt Logger metadata. */
    tl_utc_time_service_init(&service, &adapter, 0U, 1U);
    CHECK(service.trust.state == TL_RTC_TRUST_UNTRUSTED);
    CHECK(service.reason == TL_UTC_TIME_SERVICE_REASON_METADATA_UNTRUSTED);
    CHECK(fake.write_count == 0U);

    fake_set_logger_metadata(&fake, base);
    tl_utc_time_service_init(&service, &adapter, 0U, 1U);
    CHECK(service.trust.state == TL_RTC_TRUST_VERIFYING);
    tl_utc_time_service_poll(&service, 100U, 101U);
    CHECK(service.trust.state == TL_RTC_TRUST_VERIFYING);
    CHECK(service.reason == TL_UTC_TIME_SERVICE_REASON_NONE &&
          !service.anchor.trusted);
    CHECK(fake_set_unix(&fake, base + 1U));
    tl_utc_time_service_poll(&service, 1200U, 1202U);
    CHECK(tl_utc_time_service_is_trusted(&service));
    CHECK(service.anchor.trusted && service.anchor.generation == 1U);
    CHECK(tl_utc_time_service_lookup(&service, 2201U, &utc));
    CHECK(utc == base + 2U);
    CHECK(tl_utc_time_service_lookup(&service, 1000U, &utc));
    CHECK(utc == base);
    tl_utc_time_service_get_diagnostics(&service, &diagnostics);
    CHECK(diagnostics.trust_state == TL_RTC_TRUST_TRUSTED &&
          diagnostics.metadata_valid && diagnostics.anchor.trusted);
    CHECK(fake.write_count == 0U);
    return 0;
}

static int test_faults_invalidate_anchor(void) {
    TlRtcFake fake;
    TlRtcAdapter adapter;
    TlUtcTimeService service;
    TlRtcAdapterOps ops;
    uint32_t base = UINT32_C(1735689600);
    uint32_t utc;

    tl_rtc_fake_init(&fake);
    CHECK(fake_set_unix(&fake, base));
    fake_set_logger_metadata(&fake, base);
    ops = tl_rtc_fake_ops(&fake);
    tl_rtc_adapter_init(&adapter, &ops);
    tl_utc_time_service_init(&service, &adapter, 0U, 1U);
    CHECK(fake_set_unix(&fake, base + 1U));
    tl_utc_time_service_poll(&service, 1200U, 1201U);
    CHECK(tl_utc_time_service_is_trusted(&service));
    CHECK(fake_set_unix(&fake, base)); /* RTC moves backwards after TRUSTED. */
    tl_utc_time_service_poll(&service, 1300U, 1301U);
    CHECK(service.trust.state == TL_RTC_TRUST_FAULT && !service.anchor.trusted);
    CHECK(!tl_utc_time_service_lookup(&service, 1301U, &utc));

    tl_utc_time_service_init(&service, &adapter, 2000U, 2001U);
    CHECK(fake_set_unix(&fake, base + 1U));
    tl_utc_time_service_poll(&service, 3200U, 3201U);
    CHECK(tl_utc_time_service_is_trusted(&service));
    fake.fail_calendar_read = true;
    tl_utc_time_service_poll(&service, 3300U, 3301U);
    CHECK(service.trust.state == TL_RTC_TRUST_FAULT && !service.anchor.trusted);
    CHECK(service.reason == TL_UTC_TIME_SERVICE_REASON_ADAPTER_ERROR);

    fake.fail_calendar_read = false;
    CHECK(fake_set_unix(&fake, base + 2U));
    fake_set_logger_metadata(&fake, base + 2U);
    tl_utc_time_service_init(&service, &adapter, 4000U, 4001U);
    tl_utc_time_service_poll(&service, 6300U, 6301U); /* Calendar did not advance. */
    CHECK(service.trust.state == TL_RTC_TRUST_UNTRUSTED && !service.anchor.trusted);
    CHECK(service.reason == TL_UTC_TIME_SERVICE_REASON_RTC_TRUST_LOST);
    return 0;
}

static int test_setup_invalidates_old_anchor(void) {
    TlRtcFake fake;
    TlRtcAdapter adapter;
    TlUtcTimeService service;
    TlRtcAdapterOps ops;
    uint32_t base = UINT32_C(1735689600);
    uint32_t utc;

    tl_rtc_fake_init(&fake);
    CHECK(fake_set_unix(&fake, base));
    fake_set_logger_metadata(&fake, base);
    ops = tl_rtc_fake_ops(&fake);
    tl_rtc_adapter_init(&adapter, &ops);
    tl_utc_time_service_init(&service, &adapter, 0U, 1U);
    CHECK(fake_set_unix(&fake, base + 1U));
    tl_utc_time_service_poll(&service, 1200U, 1201U);
    CHECK(tl_utc_time_service_is_trusted(&service));
    CHECK(tl_utc_time_service_apply_setup(&service, true, base - 60U,
                                          1300U, 1301U) == TL_RTC_ADAPTER_OK);
    CHECK(service.trust.state == TL_RTC_TRUST_VERIFYING && !service.anchor.trusted);
    CHECK(!tl_utc_time_service_lookup(&service, 1301U, &utc));
    CHECK(fake_set_unix(&fake, base - 59U));
    tl_utc_time_service_poll(&service, 2500U, 2501U);
    CHECK(tl_utc_time_service_is_trusted(&service));
    CHECK(fake.write_count >= 4U);
    CHECK(tl_utc_time_service_apply_setup(&service, false, base,
                                          2600U, 2601U) == TL_RTC_ADAPTER_NOT_AUTHORIZED);
    CHECK(service.trust.state == TL_RTC_TRUST_UNTRUSTED && !service.anchor.trusted);
    return 0;
}

static int test_wrap_age_and_ambiguity(void) {
    TlRtcFake fake;
    TlRtcAdapter adapter;
    TlUtcTimeService service;
    TlRtcAdapterOps ops;
    uint32_t base = UINT32_C(1735689600);
    uint32_t utc;

    tl_rtc_fake_init(&fake);
    CHECK(fake_set_unix(&fake, base));
    fake_set_logger_metadata(&fake, base);
    ops = tl_rtc_fake_ops(&fake);
    tl_rtc_adapter_init(&adapter, &ops);
    tl_utc_time_service_init(&service, &adapter, UINT32_MAX - 200U,
                             UINT32_MAX - 100U);
    CHECK(fake_set_unix(&fake, base + 1U));
    tl_utc_time_service_poll(&service, 1100U, 1101U);
    CHECK(tl_utc_time_service_is_trusted(&service));
    CHECK(tl_utc_time_service_lookup(&service, 2100U, &utc) && utc == base + 2U);
    CHECK(!tl_utc_time_service_lookup(&service,
          service.anchor.monotonic_ms + TL_UTC_ANCHOR_MAX_AGE_MS + 1U, &utc));
    CHECK(!tl_utc_time_service_lookup(&service,
          service.anchor.monotonic_ms + UINT32_C(0x80000000), &utc));
    tl_utc_time_service_invalidate(&service);
    CHECK(service.trust.state == TL_RTC_TRUST_FAULT && !service.anchor.trusted);
    return 0;
}

int main(void) {
    if (test_rc_f4_metadata_is_observational() != 0 ||
        test_boot_paths_and_verification() != 0 ||
        test_faults_invalidate_anchor() != 0 ||
        test_setup_invalidates_old_anchor() != 0 ||
        test_wrap_age_and_ambiguity() != 0) return 1;
    puts("utc time service: 5 integration scenario groups passed");
    return 0;
}
