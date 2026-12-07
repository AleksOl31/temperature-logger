#include "rtc_commissioning.h"
#include "rtc_fake.h"

#include <stdio.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "CHECK failed: %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; \
} } while (0)

typedef struct { TlRtcAdapter adapter; TlRtcFake fake; unsigned calls; } Fixture;

static TlRtcAdapterStatus execute(TlRtcCommissioning *commissioning, void *context) {
    Fixture *fixture = context;
    ++fixture->calls;
    if (commissioning == NULL) return TL_RTC_ADAPTER_INVALID_ARGUMENT;
    (void)fixture->adapter.ops.read_bdcr(fixture->adapter.ops.context,
                                         &commissioning->initial_bdcr);
    commissioning->initial_bdcr_valid = true;
    TlRtcAdapterStatus status = tl_rtc_adapter_bootstrap(&fixture->adapter, true);
    (void)fixture->adapter.ops.read_bdcr(fixture->adapter.ops.context,
                                         &commissioning->final_bdcr);
    commissioning->final_bdcr_valid = true;
    commissioning->lse_ready_after_attempt = commissioning->final_bdcr.lse_ready;
    commissioning->prescalers_configured = status == TL_RTC_ADAPTER_OK;
    return status;
}

static void poll(TlRtcCommissioning *c, bool pressed, uint32_t now) {
    tl_rtc_commissioning_poll(c, pressed, now);
}

static void poll_pc13(TlRtcCommissioning *c, bool pc13_is_high, uint32_t now) {
    poll(c, tl_rtc_commissioning_pressed_from_pc13_level(pc13_is_high), now);
}

static void init_empty_fixture(Fixture *fixture, TlRtcCommissioning *commissioning) {
    TlRtcAdapterOps ops;
    tl_rtc_fake_init(&fixture->fake);
    fixture->fake.bdcr.clock_source = TL_RTC_CLOCK_SOURCE_NONE;
    fixture->fake.bdcr.lse_ready = false;
    fixture->fake.bdcr.rtc_enabled = false;
    ops = tl_rtc_fake_ops(&fixture->fake);
    tl_rtc_adapter_init(&fixture->adapter, &ops);
    tl_rtc_commissioning_init(commissioning, execute, fixture);
}

static int test_pc13_polarity_and_boot_safety(void) {
    Fixture released = {0};
    Fixture held = {0};
    TlRtcCommissioning released_commissioning;
    TlRtcCommissioning held_commissioning;

    CHECK(!tl_rtc_commissioning_pressed_from_pc13_level(true));
    CHECK(tl_rtc_commissioning_pressed_from_pc13_level(false));

    init_empty_fixture(&released, &released_commissioning);
    /* Physical HIGH is an idle, released B1. */
    poll_pc13(&released_commissioning, true, 0U);
    poll_pc13(&released_commissioning, true, 31U);
    CHECK(released_commissioning.state == TL_RTC_COMMISSIONING_IDLE);
    poll_pc13(&released_commissioning, true, 10000U);
    CHECK(released.calls == 0U);

    init_empty_fixture(&held, &held_commissioning);
    /* Physical LOW at boot is a held B1 and must not authorize bootstrap. */
    poll_pc13(&held_commissioning, false, 0U);
    poll_pc13(&held_commissioning, false, 31U);
    poll_pc13(&held_commissioning, false, 10000U);
    CHECK(held_commissioning.state == TL_RTC_COMMISSIONING_DISABLED);
    CHECK(held.calls == 0U);
    return 0;
}

static int test_sequence_and_safety(void) {
    Fixture f = {0}; TlRtcCommissioning c;
    init_empty_fixture(&f, &c);
    /* The complete successful path is expressed using physical PC13 levels. */
    poll_pc13(&c, true, 0U); poll_pc13(&c, true, 31U);
    CHECK(c.state == TL_RTC_COMMISSIONING_IDLE && f.calls == 0U);
    poll_pc13(&c, false, 100U); poll_pc13(&c, false, 131U);
    poll_pc13(&c, false, 2131U); CHECK(c.state == TL_RTC_COMMISSIONING_ARMED);
    poll_pc13(&c, true, 2200U); poll_pc13(&c, true, 2231U);
    CHECK(c.state == TL_RTC_COMMISSIONING_CONFIRMING);
    poll_pc13(&c, false, 2300U); poll_pc13(&c, false, 2331U);
    poll_pc13(&c, false, 4331U); poll_pc13(&c, false, 4332U);
    CHECK(c.state == TL_RTC_COMMISSIONING_SUCCEEDED && f.calls == 1U);
    CHECK(f.fake.empty_domain_initializations == 1U && f.fake.calendar_write_count == 0U);
    CHECK(f.fake.write_count == 0U && f.fake.bdrst_attempt_count == 0U);
    poll(&c, false, 5000U); poll(&c, true, 8000U); CHECK(f.calls == 1U);
    return 0;
}

static int test_rejections_debounce_and_rollover(void) {
    Fixture f = {0}; TlRtcCommissioning c; TlRtcAdapterOps ops;
    tl_rtc_fake_init(&f.fake); f.fake.bdcr.clock_source = TL_RTC_CLOCK_SOURCE_NONE;
    f.fake.bdcr.lse_ready = false; f.fake.bdcr.rtc_enabled = false;
    f.fake.backup[7] = 1U;
    ops = tl_rtc_fake_ops(&f.fake); tl_rtc_adapter_init(&f.adapter, &ops);
    tl_rtc_commissioning_init(&c, execute, &f);
    poll(&c, true, UINT32_MAX - 20U); poll(&c, true, 20U);
    CHECK(c.state == TL_RTC_COMMISSIONING_DISABLED && f.calls == 0U);
    poll(&c, false, 30U); poll(&c, false, 61U); /* release is required */
    poll(&c, true, 100U); poll(&c, false, 110U); poll(&c, false, 141U);
    CHECK(c.state == TL_RTC_COMMISSIONING_IDLE && f.calls == 0U);
    poll(&c, true, 200U); poll(&c, true, 231U); poll(&c, true, 2231U);
    poll(&c, false, 2300U); poll(&c, false, 2331U);
    poll(&c, true, 2400U); poll(&c, true, 2431U); poll(&c, true, 4431U); poll(&c, true, 4432U);
    CHECK(c.state == TL_RTC_COMMISSIONING_FAILED && f.calls == 1U);
    CHECK(c.last_status == TL_RTC_ADAPTER_BOOTSTRAP_METADATA_NOT_EMPTY);
    return 0;
}

static int test_physical_short_press_bounce_and_confirmation_expiry(void) {
    Fixture f = {0}; TlRtcCommissioning c;
    init_empty_fixture(&f, &c);
    poll_pc13(&c, true, 0U); poll_pc13(&c, true, 31U);

    /* A physical LOW shorter than debounce must not arm commissioning. */
    poll_pc13(&c, false, 100U); poll_pc13(&c, true, 120U);
    poll_pc13(&c, true, 151U);
    CHECK(c.state == TL_RTC_COMMISSIONING_IDLE && f.calls == 0U);

    /* First long LOW arms, but a missing second phase times out harmlessly. */
    poll_pc13(&c, false, 200U); poll_pc13(&c, false, 231U);
    poll_pc13(&c, false, 2231U);
    CHECK(c.state == TL_RTC_COMMISSIONING_ARMED);
    poll_pc13(&c, true, 2300U); poll_pc13(&c, true, 2331U);
    CHECK(c.state == TL_RTC_COMMISSIONING_CONFIRMING);
    poll_pc13(&c, true, 7332U);
    CHECK(c.state == TL_RTC_COMMISSIONING_IDLE && f.calls == 0U);

    /* Once ARMED, keeping the physical button LOW cannot execute without release. */
    poll_pc13(&c, false, 8000U); poll_pc13(&c, false, 8031U);
    poll_pc13(&c, false, 10031U);
    CHECK(c.state == TL_RTC_COMMISSIONING_ARMED && f.calls == 0U);
    return 0;
}

int main(void) {
    if (test_pc13_polarity_and_boot_safety() || test_sequence_and_safety() ||
        test_rejections_debounce_and_rollover() ||
        test_physical_short_press_bounce_and_confirmation_expiry()) return 1;
    puts("rtc commissioning: physical PC13 polarity, sequence and rejections passed");
    return 0;
}
