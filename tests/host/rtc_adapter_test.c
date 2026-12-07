#include "rtc_adapter.h"
#include "rtc_fake.h"
#include "utc_service.h"

#include <stdio.h>

#define CHECK(value) do { if (!(value)) { \
    printf("check failed at %s:%d: %s\n", __FILE__, __LINE__, #value); return 1; \
} } while (0)

static int test_calendar(void) {
    TlRtcCalendar leap = {2024U, 2U, 29U, 4U, 23U, 59U, 59U};
    TlRtcCalendar result;
    uint32_t seconds;
    CHECK(tl_rtc_calendar_is_valid(&leap));
    CHECK(tl_rtc_calendar_to_unix_seconds(&leap, &seconds));
    CHECK(tl_rtc_calendar_from_unix_seconds(seconds, &result));
    CHECK(result.year == leap.year && result.month == leap.month &&
          result.day == leap.day && result.hour == leap.hour &&
          result.minute == leap.minute && result.second == leap.second);
    leap.year = 2100U;
    CHECK(!tl_rtc_calendar_is_valid(&leap));
    return 0;
}

static int test_bdcr_table(void) {
    TlRtcFake fake;
    TlRtcAdapter adapter;
    TlRtcAdapterOps ops;
    tl_rtc_fake_init(&fake);
    ops = tl_rtc_fake_ops(&fake);
    tl_rtc_adapter_init(&adapter, &ops);
    CHECK(tl_rtc_adapter_initialize(&adapter) == TL_RTC_ADAPTER_OK);
    CHECK(fake.empty_domain_initializations == 0U);
    fake.bdcr.clock_source = TL_RTC_CLOCK_SOURCE_NONE;
    adapter.initialized = false;
    CHECK(tl_rtc_adapter_initialize(&adapter) == TL_RTC_ADAPTER_RTC_NOT_CONFIGURED);
    CHECK(fake.empty_domain_initializations == 0U && fake.backup_access_count == 0U);
    fake.bdcr.clock_source = TL_RTC_CLOCK_SOURCE_LSI;
    adapter.initialized = false;
    CHECK(tl_rtc_adapter_initialize(&adapter) == TL_RTC_ADAPTER_CLOCK_SOURCE_CONFLICT);
    fake.bdcr.clock_source = TL_RTC_CLOCK_SOURCE_HSE;
    CHECK(tl_rtc_adapter_initialize(&adapter) == TL_RTC_ADAPTER_CLOCK_SOURCE_CONFLICT);
    fake.bdcr.clock_source = TL_RTC_CLOCK_SOURCE_LSE;
    fake.bdcr.lse_ready = false;
    CHECK(tl_rtc_adapter_initialize(&adapter) == TL_RTC_ADAPTER_LSE_NOT_READY);
    fake.bdcr.lse_ready = true;
    fake.bdcr.rtc_enabled = false;
    CHECK(tl_rtc_adapter_initialize(&adapter) == TL_RTC_ADAPTER_RTC_DISABLED);
    return 0;
}

static void set_empty_domain(TlRtcFake *fake) {
    fake->bdcr.clock_source = TL_RTC_CLOCK_SOURCE_NONE;
    fake->bdcr.lse_ready = false;
    fake->bdcr.rtc_enabled = false;
}

static int test_explicit_bootstrap(void) {
    TlRtcFake fake;
    TlRtcAdapter adapter;
    TlRtcAdapterOps ops;
    uint8_t writes_before;

    tl_rtc_fake_init(&fake);
    set_empty_domain(&fake);
    ops = tl_rtc_fake_ops(&fake);
    tl_rtc_adapter_init(&adapter, &ops);
    CHECK(tl_rtc_adapter_bootstrap(&adapter, false) == TL_RTC_ADAPTER_NOT_AUTHORIZED);
    CHECK(fake.empty_domain_initializations == 0U && fake.backup_access_count == 0U &&
          fake.calendar_write_count == 0U && fake.write_count == 0U);

    fake.target_supported = false;
    CHECK(tl_rtc_adapter_bootstrap(&adapter, true) == TL_RTC_ADAPTER_UNSUPPORTED_TARGET);
    fake.target_supported = true;
    fake.backup[19] = UINT32_C(0xA5A5A5A5);
    CHECK(tl_rtc_adapter_bootstrap(&adapter, true) ==
          TL_RTC_ADAPTER_BOOTSTRAP_METADATA_NOT_EMPTY);
    fake.backup[19] = 0U;
    CHECK(tl_rtc_adapter_bootstrap(&adapter, true) == TL_RTC_ADAPTER_OK);
    CHECK(fake.empty_domain_initializations == 1U && fake.backup_access_count == 1U &&
          fake.backup_access_disable_count == 1U && fake.bdcr_write_count == 3U &&
          fake.prescaler_write_count == 1U && fake.rtcsel_change_attempt_count == 1U);
    CHECK(fake.bdrst_attempt_count == 0U && fake.calendar_write_count == 0U &&
          fake.write_count == 0U && adapter.initialized);
    writes_before = fake.bdcr_write_count;
    CHECK(tl_rtc_adapter_bootstrap(&adapter, true) == TL_RTC_ADAPTER_OK);
    CHECK(fake.bdcr_write_count == writes_before &&
          fake.empty_domain_initializations == 1U);
    return 0;
}

static int test_bootstrap_refusals_and_partial_state(void) {
    TlRtcFake fake;
    TlRtcAdapter adapter;
    TlRtcAdapterOps ops;

    tl_rtc_fake_init(&fake);
    ops = tl_rtc_fake_ops(&fake);
    tl_rtc_adapter_init(&adapter, &ops);
    fake.bdcr.clock_source = TL_RTC_CLOCK_SOURCE_LSI;
    CHECK(tl_rtc_adapter_bootstrap(&adapter, true) == TL_RTC_ADAPTER_CLOCK_SOURCE_CONFLICT);
    CHECK(fake.backup_access_count == 0U && fake.bdcr_write_count == 0U);
    fake.bdcr.clock_source = TL_RTC_CLOCK_SOURCE_HSE;
    CHECK(tl_rtc_adapter_bootstrap(&adapter, true) == TL_RTC_ADAPTER_CLOCK_SOURCE_CONFLICT);
    fake.bdcr.clock_source = TL_RTC_CLOCK_SOURCE_LSE;
    fake.bdcr.lse_ready = false;
    fake.bdcr.rtc_enabled = false;
    CHECK(tl_rtc_adapter_bootstrap(&adapter, true) == TL_RTC_ADAPTER_LSE_NOT_READY);
    fake.bdcr.lse_ready = true;
    CHECK(tl_rtc_adapter_bootstrap(&adapter, true) == TL_RTC_ADAPTER_RTC_DISABLED);

    set_empty_domain(&fake);
    fake.fail_backup_access = true;
    CHECK(tl_rtc_adapter_bootstrap(&adapter, true) == TL_RTC_ADAPTER_BACKUP_ACCESS_FAILED);
    CHECK(fake.backup_access_disable_count == 0U);
    fake.fail_backup_access = false;
    fake.fail_empty_init = true;
    CHECK(tl_rtc_adapter_bootstrap(&adapter, true) ==
          TL_RTC_ADAPTER_BOOTSTRAP_CONFIGURATION_FAILED);
    CHECK(fake.backup_access_disable_count == 1U);
    fake.fail_empty_init = false;
    fake.partial_empty_init = true;
    CHECK(tl_rtc_adapter_bootstrap(&adapter, true) ==
          TL_RTC_ADAPTER_BOOTSTRAP_CONFIGURATION_FAILED);
    CHECK(fake.bdcr.clock_source == TL_RTC_CLOCK_SOURCE_LSE && !fake.bdcr.rtc_enabled);
    CHECK(tl_rtc_adapter_bootstrap(&adapter, true) == TL_RTC_ADAPTER_RTC_DISABLED);
    fake.partial_empty_init = false;

    set_empty_domain(&fake);
    fake.fail_bdcr_read_on_count = (uint8_t)(fake.bdcr_read_count + 2U);
    CHECK(tl_rtc_adapter_bootstrap(&adapter, true) == TL_RTC_ADAPTER_BACKUP_ACCESS_FAILED);
    CHECK(fake.backup_access_disable_count >= 3U);
    CHECK(fake.bdrst_attempt_count == 0U && fake.calendar_write_count == 0U &&
          fake.write_count == 0U);
    return 0;
}

static int test_metadata_and_setup(void) {
    TlRtcFake fake;
    TlRtcAdapter adapter;
    TlRtcAdapterOps ops;
    TlRtcTrustCore trust;
    TlRtcTrustMetadata metadata;
    TlRtcTrustObservation stationary;
    bool valid;
    uint32_t utc = 1735689600U;
    tl_rtc_fake_init(&fake);
    /* RC-F4-looking calendar and marker are retained but never rewritten at boot. */
    fake.calendar.year = 2025U;
    fake.calendar.hour = 3U;
    fake.backup[0] = 0x52544301U;
    fake.backup[1] = 1U;
    fake.backup[2] = 2U;
    ops = tl_rtc_fake_ops(&fake);
    tl_rtc_adapter_init(&adapter, &ops);
    CHECK(tl_rtc_adapter_read_metadata(&adapter, &metadata, &valid) == TL_RTC_ADAPTER_OK);
    CHECK(!valid && fake.write_count == 0U);
    fake.backup[0] = TL_RTC_TRUST_METADATA_MARKER;
    fake.backup[1] = utc;
    fake.backup[2] = 0U;
    CHECK(tl_rtc_adapter_read_metadata(&adapter, &metadata, &valid) == TL_RTC_ADAPTER_OK);
    CHECK(!valid && fake.write_count == 0U);
    CHECK(tl_rtc_adapter_set_utc(&adapter, false, utc, 10U, &trust) ==
          TL_RTC_ADAPTER_NOT_AUTHORIZED);
    CHECK(fake.write_count == 0U);
    CHECK(tl_rtc_adapter_set_utc(&adapter, true, 1U, 10U, &trust) ==
          TL_RTC_ADAPTER_UTC_OUT_OF_RANGE);
    CHECK(fake.write_count == 0U);
    CHECK(tl_rtc_adapter_set_utc(&adapter, true, utc, 10U, &trust) == TL_RTC_ADAPTER_OK);
    CHECK(trust.state == TL_RTC_TRUST_VERIFYING);
    CHECK(fake.backup[0] == TL_RTC_TRUST_METADATA_MARKER);
    CHECK(fake.write_count >= 4U && fake.write_order[0] == 0U &&
          fake.write_order[1] == 1U && fake.write_order[2] == 2U &&
          fake.write_order[3] == 0U);
    CHECK(tl_rtc_adapter_read_metadata(&adapter, &metadata, &valid) == TL_RTC_ADAPTER_OK && valid);
    stationary.clock_ready = true;
    stationary.calendar_valid = true;
    stationary.unix_seconds = utc;
    stationary.monotonic_ms = 10U + TL_RTC_TRUST_VERIFY_TIMEOUT_MS;
    tl_rtc_trust_poll(&trust, &stationary);
    CHECK(trust.state == TL_RTC_TRUST_UNTRUSTED);
    return 0;
}

static int test_setup_failures(void) {
    TlRtcFake fake;
    TlRtcAdapter adapter;
    TlRtcAdapterOps ops;
    TlRtcTrustCore trust;
    tl_rtc_fake_init(&fake);
    ops = tl_rtc_fake_ops(&fake);
    tl_rtc_adapter_init(&adapter, &ops);
    fake.fail_calendar_write = true;
    CHECK(tl_rtc_adapter_set_utc(&adapter, true, 1735689600U, 0U, &trust) ==
          TL_RTC_ADAPTER_CALENDAR_WRITE_FAILED);
    CHECK(fake.backup[0] == 0U);
    fake.fail_calendar_write = false;
    fake.corrupt_calendar_readback = true;
    CHECK(tl_rtc_adapter_set_utc(&adapter, true, 1735689600U, 0U, &trust) ==
          TL_RTC_ADAPTER_CALENDAR_VERIFY_FAILED);
    CHECK(fake.backup[0] == 0U);
    fake.corrupt_calendar_readback = false;
    fake.fail_backup_write_index = 2U;
    CHECK(tl_rtc_adapter_set_utc(&adapter, true, 1735689600U, 0U, &trust) ==
          TL_RTC_ADAPTER_BKP2_WRITE_FAILED);
    CHECK(fake.backup[0] == 0U);
    return 0;
}

static int test_setup_diagnostics_and_ignored_writes(void) {
    TlRtcFake fake;
    TlRtcAdapter adapter;
    TlRtcAdapterOps ops;
    TlRtcTrustCore trust;
    TlRtcSetupDiagnostics diagnostics;
    const uint32_t utc = 1735689600U;

    tl_rtc_fake_init(&fake);
    ops = tl_rtc_fake_ops(&fake);
    tl_rtc_adapter_init(&adapter, &ops);
    fake.fail_backup_access = true;
    CHECK(tl_rtc_adapter_set_utc(&adapter, true, utc, 0U, &trust) ==
          TL_RTC_ADAPTER_DBP_NOT_READY);
    tl_rtc_adapter_get_last_setup_diagnostics(&adapter, &diagnostics);
    CHECK(diagnostics.version == TL_RTC_SETUP_DIAGNOSTICS_VERSION &&
          diagnostics.step == TL_RTC_SETUP_STEP_DBP_ENABLE &&
          diagnostics.result == TL_RTC_ADAPTER_DBP_NOT_READY &&
          diagnostics.dbp_ready == 0U && fake.calendar_write_count == 0U);

    tl_rtc_fake_init(&fake);
    ops = tl_rtc_fake_ops(&fake);
    tl_rtc_adapter_init(&adapter, &ops);
    fake.dbp_already_open = true;
    fake.drop_backup_write_index = 1U;
    CHECK(tl_rtc_adapter_set_utc(&adapter, true, utc, 0U, &trust) ==
          TL_RTC_ADAPTER_BKP1_READBACK_MISMATCH);
    tl_rtc_adapter_get_last_setup_diagnostics(&adapter, &diagnostics);
    CHECK(diagnostics.attempt == 1U && diagnostics.dbp_before == 1U &&
          diagnostics.dbp_after == 1U && diagnostics.dbp_ready == 1U &&
          diagnostics.step == TL_RTC_SETUP_STEP_BKP1_READBACK &&
          diagnostics.expected_value == utc && diagnostics.observed_value == 0U &&
          diagnostics.last_successful_step == TL_RTC_SETUP_STEP_CALENDAR_VERIFY &&
          fake.backup[0] == 0U && fake.backup[2] == 0U);

    tl_rtc_fake_init(&fake);
    ops = tl_rtc_fake_ops(&fake);
    tl_rtc_adapter_init(&adapter, &ops);
    fake.drop_backup_write_index = 2U;
    CHECK(tl_rtc_adapter_set_utc(&adapter, true, utc, 0U, &trust) ==
          TL_RTC_ADAPTER_BKP2_READBACK_MISMATCH);
    tl_rtc_adapter_get_last_setup_diagnostics(&adapter, &diagnostics);
    CHECK(diagnostics.step == TL_RTC_SETUP_STEP_BKP2_READBACK &&
          diagnostics.expected_value != 0U && diagnostics.observed_value == 0U &&
          fake.backup[0] == 0U && fake.backup[1] == utc);

    tl_rtc_fake_init(&fake);
    ops = tl_rtc_fake_ops(&fake);
    tl_rtc_adapter_init(&adapter, &ops);
    fake.drop_backup_write_index = 0U;
    CHECK(tl_rtc_adapter_set_utc(&adapter, true, utc, 0U, &trust) ==
          TL_RTC_ADAPTER_BKP0_READBACK_MISMATCH);
    tl_rtc_adapter_get_last_setup_diagnostics(&adapter, &diagnostics);
    CHECK(diagnostics.step == TL_RTC_SETUP_STEP_BKP0_COMMIT_READBACK &&
          diagnostics.expected_value == TL_RTC_TRUST_METADATA_MARKER &&
          diagnostics.observed_value == 0U && fake.backup[0] == 0U &&
          fake.backup[1] == utc && fake.backup[2] != 0U);
    return 0;
}

static int test_service(void) {
    TlUtcService service;
    TlUtcServiceReply reply;
    char command[48];
    tl_utc_service_init(&service, 1U);
    reply = tl_utc_service_handle(&service, "UTC,ARM", 100U);
    CHECK(reply.code == TL_UTC_SERVICE_REPLY_ARMED && reply.nonce != 0U);
    (void)snprintf(command, sizeof(command), "UTC,SET,1735689600,%lu",
                   (unsigned long)reply.nonce);
    reply = tl_utc_service_handle(&service, command, 101U);
    CHECK(reply.code == TL_UTC_SERVICE_REPLY_SET_AUTHORIZED &&
          reply.unix_seconds == 1735689600U);
    CHECK(tl_utc_service_handle(&service, command, 102U).code ==
          TL_UTC_SERVICE_REPLY_NOT_ARMED);
    reply = tl_utc_service_handle(&service, "UTC,ARM", 200U);
    (void)snprintf(command, sizeof(command), "UTC,SET,1735689600,%lu",
                   (unsigned long)(reply.nonce + 1U));
    CHECK(tl_utc_service_handle(&service, command, 201U).code ==
          TL_UTC_SERVICE_REPLY_NONCE_MISMATCH);
    reply = tl_utc_service_handle(&service, "UTC,ARM", 300U);
    CHECK(tl_utc_service_handle(&service, "UTC,SET,abc,1", 301U).code ==
          TL_UTC_SERVICE_REPLY_SYNTAX_ERROR);
    CHECK(tl_utc_service_handle(&service, "UTC,ARM", 400U).code ==
          TL_UTC_SERVICE_REPLY_ARMED);
    CHECK(tl_utc_service_handle(&service, "UTC,SET,1735689600,1",
                                400U + TL_UTC_SERVICE_ARM_WINDOW_MS + 1U).code ==
          TL_UTC_SERVICE_REPLY_EXPIRED);
    reply = tl_utc_service_handle(&service, "UTC,ARM", 500U);
    (void)snprintf(command, sizeof(command), "UTC,SET,1735689600,%lu,2",
                   (unsigned long)reply.nonce);
    CHECK(tl_utc_service_handle(&service, command, 501U).code ==
          TL_UTC_SERVICE_REPLY_SYNTAX_ERROR);
    CHECK(tl_utc_service_handle(&service, command, 502U).code ==
          TL_UTC_SERVICE_REPLY_NOT_ARMED);
    return 0;
}

int main(void) {
    if (test_calendar() != 0 || test_bdcr_table() != 0 ||
        test_explicit_bootstrap() != 0 ||
        test_bootstrap_refusals_and_partial_state() != 0 ||
        test_metadata_and_setup() != 0 || test_setup_failures() != 0 ||
        test_setup_diagnostics_and_ignored_writes() != 0 || test_service() != 0) return 1;
    puts("rtc adapter, bootstrap and UTC service: 8 scenario groups passed");
    return 0;
}
