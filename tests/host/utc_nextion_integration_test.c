#include "nextion_protocol.h"
#include "rtc_fake.h"
#include "utc_setup_session.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    TlUtcSetupSession session;
    uint32_t now_ms;
    char nonce[16];
    TlUtcServiceReplyCode last_code;
    TlRtcAdapterStatus last_setup_status;
} UtcNextionFixture;

static uint32_t fixture_now(void *context) {
    return ((UtcNextionFixture *)context)->now_ms;
}

static void service_line(const char *line, void *context) {
    UtcNextionFixture *fixture = context;
    TlUtcSetupSessionReply reply;

    tl_utc_setup_session_handle(&fixture->session, line, &reply);
    fixture->last_code = reply.command.code;
    fixture->last_setup_status = reply.setup_status;
    if (reply.command.code == TL_UTC_SERVICE_REPLY_ARMED) {
        (void)snprintf(fixture->nonce, sizeof(fixture->nonce), "%lu",
                       (unsigned long)reply.command.nonce);
    }
}

static void feed_line(TlNextionProtocol *protocol, const char *line) {
    size_t index;
    for (index = 0U; line[index] != '\0'; ++index) {
        tl_nextion_rx_isr(protocol, (uint8_t)line[index]);
    }
    tl_nextion_poll(protocol);
}

static void advance_fake_calendar(TlRtcFake *fake) {
    uint32_t unix_seconds;

    assert(tl_rtc_calendar_to_unix_seconds(&fake->calendar, &unix_seconds));
    assert(tl_rtc_calendar_from_unix_seconds(unix_seconds + 1U, &fake->calendar));
}

int main(void) {
    TlRtcFake fake;
    TlRtcAdapter adapter;
    TlRtcAdapterOps ops;
    TlNextionProtocol protocol;
    UtcNextionFixture fixture;
    char command[TL_UTC_SERVICE_COMMAND_MAX_BYTES];

    memset(&fixture, 0, sizeof(fixture));
    tl_rtc_fake_init(&fake);
    ops = tl_rtc_fake_ops(&fake);
    tl_rtc_adapter_init(&adapter, &ops);
    /* This seed yields a nonce above INT32_MAX, exercised as decimal HMI text. */
    tl_utc_setup_session_init(&fixture.session, &adapter, fixture_now, &fixture,
                              UINT32_C(0x80000000));
    assert(fixture.session.initialized);
    assert(fake.calendar_write_count == 0U && fake.write_count == 0U);
    tl_nextion_init(&protocol, NULL, NULL);
    tl_nextion_set_service_line_callback(&protocol, service_line, &fixture);

    feed_line(&protocol, "UTC,ARM\r\n");
    assert(fixture.last_code == TL_UTC_SERVICE_REPLY_ARMED);
    assert(fixture.session.authorization.nonce > UINT32_C(2147483647));
    assert(fixture.nonce[0] != '\0');

    (void)snprintf(command, sizeof(command), "UTC,SETCAL,2040,2,29,12,34,0,%s\r\n",
                   fixture.nonce);
    feed_line(&protocol, command);
    assert(fixture.last_code == TL_UTC_SERVICE_REPLY_SET_AUTHORIZED);
    assert(fixture.last_setup_status == TL_RTC_ADAPTER_OK);
    assert(fake.calendar.year == 2040U && fake.calendar.month == 2U &&
           fake.calendar.day == 29U && fake.calendar.hour == 12U &&
           fake.calendar.minute == 34U && fake.calendar.second == 0U);
    assert(fixture.session.runtime.service.trust.state == TL_RTC_TRUST_VERIFYING);

    /* A replay cannot create a second RTC write. */
    feed_line(&protocol, command);
    assert(fixture.last_code == TL_UTC_SERVICE_REPLY_NOT_ARMED);
    assert(fake.calendar_write_count == 1U);

    advance_fake_calendar(&fake);
    fixture.now_ms = 1400U;
    tl_utc_setup_session_poll(&fixture.session);
    assert(tl_utc_time_service_is_trusted(&fixture.session.runtime.service));
    assert(protocol.protocol_errors == 0U);
    return 0;
}
