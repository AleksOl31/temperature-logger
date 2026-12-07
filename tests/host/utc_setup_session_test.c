#include "rtc_fake.h"
#include "utc_setup_session.h"

#include <stdio.h>

#define CHECK(value) do { if (!(value)) { \
    printf("check failed at %s:%d: %s\n", __FILE__, __LINE__, #value); return 1; \
} } while (0)

typedef struct { uint32_t now_ms; } FakeTick;

static uint32_t fake_now(void *context) { return ((FakeTick *)context)->now_ms; }

static bool fake_set_unix(TlRtcFake *fake, uint32_t unix_seconds) {
    return tl_rtc_calendar_from_unix_seconds(unix_seconds, &fake->calendar);
}

static void start(TlRtcFake *fake, TlRtcAdapter *adapter,
                  TlUtcSetupSession *session, FakeTick *tick) {
    TlRtcAdapterOps ops = tl_rtc_fake_ops(fake);
    tl_rtc_adapter_init(adapter, &ops);
    tl_utc_setup_session_init(session, adapter, fake_now, tick, UINT32_C(0x12345678));
}

static int test_authorization_and_one_time_setup(void) {
    TlRtcFake fake;
    TlRtcAdapter adapter;
    TlUtcSetupSession session;
    TlUtcSetupSessionReply reply;
    FakeTick tick = {0U};
    char command[48];

    tl_rtc_fake_init(&fake);
    start(&fake, &adapter, &session, &tick);
    CHECK(session.initialized && fake.calendar_write_count == 0U && fake.write_count == 0U);
    tl_utc_setup_session_handle(&session, "UTC,SET,1735689600,1", &reply);
    CHECK(reply.command.code == TL_UTC_SERVICE_REPLY_NOT_ARMED && !reply.setup_attempted);
    tl_utc_setup_session_handle(&session, "UTC,ARM", &reply);
    CHECK(reply.command.code == TL_UTC_SERVICE_REPLY_ARMED && reply.command.nonce != 0U);
    (void)snprintf(command, sizeof(command), "UTC,SET,1735689600,%lu",
                   (unsigned long)reply.command.nonce);
    tick.now_ms = 100U;
    tl_utc_setup_session_handle(&session, command, &reply);
    CHECK(reply.command.code == TL_UTC_SERVICE_REPLY_SET_AUTHORIZED &&
          reply.setup_attempted && reply.setup_status == TL_RTC_ADAPTER_OK &&
          reply.time.trust_state == TL_RTC_TRUST_VERIFYING);
    CHECK(fake.calendar_write_count == 1U && fake.write_count >= 4U &&
          fake.write_order[0] == 0U && fake.write_order[1] == 1U &&
          fake.write_order[2] == 2U && fake.write_order[3] == 0U);
    tl_utc_setup_session_handle(&session, command, &reply);
    CHECK(reply.command.code == TL_UTC_SERVICE_REPLY_NOT_ARMED &&
          session.setup_attempts == 1U);
    CHECK(fake_set_unix(&fake, UINT32_C(1735689601)));
    tick.now_ms = 1400U;
    tl_utc_setup_session_poll(&session);
    CHECK(tl_utc_time_service_is_trusted(&session.runtime.service));
    return 0;
}

static int test_rejections_and_fail_safe_states(void) {
    TlRtcFake fake;
    TlRtcAdapter adapter;
    TlUtcSetupSession session;
    TlUtcSetupSessionReply reply;
    FakeTick tick = {0U};
    char command[48];

    tl_rtc_fake_init(&fake);
    start(&fake, &adapter, &session, &tick);
    tl_utc_setup_session_handle(&session, "", &reply);
    CHECK(reply.command.code == TL_UTC_SERVICE_REPLY_SYNTAX_ERROR);
    tl_utc_setup_session_handle(&session, "UTC,AR", &reply);
    CHECK(reply.command.code == TL_UTC_SERVICE_REPLY_SYNTAX_ERROR);
    tl_utc_setup_session_handle(&session,
        "UTC,SET,173568960012345678901234567890123456789,1", &reply);
    CHECK(reply.command.code == TL_UTC_SERVICE_REPLY_SYNTAX_ERROR);
    tl_utc_setup_session_handle(&session, "UTC,ARM", &reply);
    (void)snprintf(command, sizeof(command), "UTC,SET,4102444800,%lu",
                   (unsigned long)reply.command.nonce);
    tl_utc_setup_session_handle(&session, command, &reply);
    CHECK(reply.command.code == TL_UTC_SERVICE_REPLY_TIMESTAMP_INVALID &&
          fake.calendar_write_count == 0U);
    tl_utc_setup_session_handle(&session, "UTC,ARM", &reply);
    (void)snprintf(command, sizeof(command), "UTC,SET,2147483648,%lu",
                   (unsigned long)reply.command.nonce);
    tl_utc_setup_session_handle(&session, command, &reply);
    CHECK(reply.command.code == TL_UTC_SERVICE_REPLY_SET_AUTHORIZED &&
          reply.setup_status == TL_RTC_ADAPTER_OK);
    CHECK(fake_set_unix(&fake, UINT32_C(2147483649)));
    tick.now_ms = 1300U;
    tl_utc_setup_session_poll(&session);
    CHECK(tl_utc_time_service_is_trusted(&session.runtime.service));

    tl_rtc_fake_init(&fake);
    start(&fake, &adapter, &session, &tick);
    fake.fail_calendar_write = true;
    tl_utc_setup_session_handle(&session, "UTC,ARM", &reply);
    (void)snprintf(command, sizeof(command), "UTC,SET,1735689600,%lu",
                   (unsigned long)reply.command.nonce);
    tl_utc_setup_session_handle(&session, command, &reply);
    CHECK(reply.setup_status == TL_RTC_ADAPTER_CALENDAR_WRITE_FAILED &&
          reply.time.trust_state == TL_RTC_TRUST_UNTRUSTED);

    tl_rtc_fake_init(&fake);
    start(&fake, &adapter, &session, &tick);
    /* Marker-last commit must leave the domain untrusted if a metadata write fails. */
    fake.fail_backup_write_index = 2U;
    tl_utc_setup_session_handle(&session, "UTC,ARM", &reply);
    (void)snprintf(command, sizeof(command), "UTC,SET,1735689600,%lu",
                   (unsigned long)reply.command.nonce);
    tl_utc_setup_session_handle(&session, command, &reply);
    CHECK(reply.setup_status == TL_RTC_ADAPTER_BKP2_WRITE_FAILED &&
          reply.time.trust_state == TL_RTC_TRUST_UNTRUSTED &&
          fake.backup[0] == 0U);
    return 0;
}

static int test_expiry_and_boot_are_non_writing(void) {
    TlRtcFake fake;
    TlRtcAdapter adapter;
    TlUtcSetupSession session;
    TlUtcSetupSessionReply reply;
    FakeTick tick = {0U};
    char command[48];

    tl_rtc_fake_init(&fake);
    start(&fake, &adapter, &session, &tick);
    CHECK(fake.empty_domain_initializations == 0U && fake.calendar_write_count == 0U);
    tl_utc_setup_session_handle(&session, "UTC,ARM", &reply);
    (void)snprintf(command, sizeof(command), "UTC,SET,1735689600,%lu",
                   (unsigned long)reply.command.nonce);
    tick.now_ms = TL_UTC_SERVICE_ARM_WINDOW_MS + 1U;
    tl_utc_setup_session_handle(&session, command, &reply);
    CHECK(reply.command.code == TL_UTC_SERVICE_REPLY_EXPIRED &&
          fake.calendar_write_count == 0U && fake.write_count == 0U);
    return 0;
}

static int test_calendar_authorization_and_validation(void) {
    TlRtcFake fake;
    TlRtcAdapter adapter;
    TlUtcSetupSession session;
    TlUtcSetupSessionReply reply;
    FakeTick tick = {0U};
    char command[TL_UTC_SERVICE_COMMAND_MAX_BYTES];

    tl_rtc_fake_init(&fake);
    start(&fake, &adapter, &session, &tick);
    tl_utc_setup_session_handle(&session, "UTC,ARM", &reply);
    (void)snprintf(command, sizeof(command), "UTC,SETCAL,2025,2,29,0,0,0,%lu",
                   (unsigned long)reply.command.nonce);
    tl_utc_setup_session_handle(&session, command, &reply);
    CHECK(reply.command.code == TL_UTC_SERVICE_REPLY_CALENDAR_INVALID);
    CHECK(fake.calendar_write_count == 0U && session.setup_attempts == 0U);
    /* Even a rejected complete calendar SET consumes its one-time nonce. */
    tl_utc_setup_session_handle(&session, command, &reply);
    CHECK(reply.command.code == TL_UTC_SERVICE_REPLY_NOT_ARMED);

    tl_utc_setup_session_handle(&session, "UTC,ARM", &reply);
    (void)snprintf(command, sizeof(command), "UTC,SETCAL,2040,2,29,12,34,0,%lu",
                   (unsigned long)reply.command.nonce);
    tl_utc_setup_session_handle(&session, command, &reply);
    CHECK(reply.command.code == TL_UTC_SERVICE_REPLY_SET_AUTHORIZED);
    CHECK(reply.command.unix_seconds > UINT32_C(2147483647));
    CHECK(fake.calendar.year == 2040U && fake.calendar.month == 2U &&
          fake.calendar.day == 29U && fake.calendar.hour == 12U &&
          fake.calendar.minute == 34U && fake.calendar.second == 0U);

    tl_utc_setup_session_handle(&session, "UTC,ARM", &reply);
    (void)snprintf(command, sizeof(command), "UTC,SETCAL,2100,1,1,0,0,0,%lu",
                   (unsigned long)reply.command.nonce);
    tl_utc_setup_session_handle(&session, command, &reply);
    CHECK(reply.command.code == TL_UTC_SERVICE_REPLY_CALENDAR_INVALID);
    return 0;
}

int main(void) {
    if (test_authorization_and_one_time_setup() != 0 ||
        test_rejections_and_fail_safe_states() != 0 ||
        test_expiry_and_boot_are_non_writing() != 0 ||
        test_calendar_authorization_and_validation() != 0) return 1;
    puts("utc setup session: authorization, timestamp and RTC transaction passed");
    return 0;
}
