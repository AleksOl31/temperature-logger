#include "rtc_trust_core.h"

#include <assert.h>
#include <stdio.h>

static TlRtcTrustObservation observation(uint32_t unix_seconds, uint32_t ms) {
    TlRtcTrustObservation value = {true, true, unix_seconds, ms};
    return value;
}

int main(void) {
    TlRtcTrustCore core;
    TlRtcTrustMetadata metadata = {0};
    TlRtcTrustObservation value;

    value = observation(TL_RTC_TRUST_UNIX_MIN, 0U);
    tl_rtc_trust_init(&core, &metadata, &value);
    assert(core.state == TL_RTC_TRUST_UNTRUSTED);

    tl_rtc_trust_metadata_prepare(&metadata, TL_RTC_TRUST_UNIX_MIN);
    assert(tl_rtc_trust_metadata_is_valid(&metadata));
    tl_rtc_trust_init(&core, &metadata, &value);
    assert(core.state == TL_RTC_TRUST_VERIFYING);
    value = observation(TL_RTC_TRUST_UNIX_MIN, 1199U);
    tl_rtc_trust_poll(&core, &value);
    assert(core.state == TL_RTC_TRUST_VERIFYING);
    value = observation(TL_RTC_TRUST_UNIX_MIN + 1U, 1200U);
    tl_rtc_trust_poll(&core, &value);
    assert(tl_rtc_trust_is_trusted(&core));

    metadata.crc32 ^= 1U;
    assert(!tl_rtc_trust_metadata_is_valid(&metadata));
    tl_rtc_trust_init(&core, &metadata, &value);
    assert(core.state == TL_RTC_TRUST_UNTRUSTED);
    tl_rtc_trust_metadata_prepare(&metadata, TL_RTC_TRUST_UNIX_MIN);
    metadata.marker = 0U;
    tl_rtc_trust_init(&core, &metadata, &value);
    assert(core.state == TL_RTC_TRUST_UNTRUSTED);

    tl_rtc_trust_metadata_prepare(&metadata, TL_RTC_TRUST_UNIX_MIN);
    tl_rtc_trust_init(&core, &metadata, &value);
    value = observation(TL_RTC_TRUST_UNIX_MIN + 1U, 3400U);
    tl_rtc_trust_poll(&core, &value);
    assert(core.state == TL_RTC_TRUST_UNTRUSTED);

    value = observation(TL_RTC_TRUST_UNIX_MIN + 10U, 0U);
    tl_rtc_trust_init(&core, &metadata, &value);
    value = observation(TL_RTC_TRUST_UNIX_MIN + 11U, 1200U);
    tl_rtc_trust_poll(&core, &value);
    assert(tl_rtc_trust_is_trusted(&core));
    value = observation(TL_RTC_TRUST_UNIX_MIN + 10U, 1300U);
    tl_rtc_trust_poll(&core, &value);
    assert(core.state == TL_RTC_TRUST_FAULT);

    value = observation(TL_RTC_TRUST_UNIX_MIN + 15U, 0U);
    tl_rtc_trust_init(&core, &metadata, &value);
    value = observation(TL_RTC_TRUST_UNIX_MIN + 16U, 1200U);
    tl_rtc_trust_poll(&core, &value);
    assert(tl_rtc_trust_is_trusted(&core));
    value = observation(TL_RTC_TRUST_UNIX_MIN + 16U, 3400U);
    tl_rtc_trust_poll(&core, &value);
    assert(core.state == TL_RTC_TRUST_UNTRUSTED);

    value = observation(TL_RTC_TRUST_UNIX_MIN + 20U, 0U);
    tl_rtc_trust_init(&core, &metadata, &value);
    value = observation(TL_RTC_TRUST_UNIX_MIN + 40U, 1200U);
    tl_rtc_trust_poll(&core, &value);
    assert(core.state == TL_RTC_TRUST_FAULT);

    value = observation(TL_RTC_TRUST_UNIX_MIN + 30U, UINT32_MAX - 500U);
    tl_rtc_trust_init(&core, &metadata, &value);
    value = observation(TL_RTC_TRUST_UNIX_MIN + 31U, 700U);
    tl_rtc_trust_poll(&core, &value);
    assert(tl_rtc_trust_is_trusted(&core));
    puts("rtc trust core: 9 scenarios passed");
    return 0;
}
