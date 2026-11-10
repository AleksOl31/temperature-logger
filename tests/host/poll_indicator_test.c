#include "ds18b20.h"
#include "onewire_fake.h"
#include "poll_indicator.h"

#include <stdio.h>

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            (void)printf("%s:%d: %s\n", __FILE__, __LINE__, #condition);     \
            return false;                                                       \
        }                                                                       \
    } while (0)

typedef struct {
    bool state;
    uint32_t on_count;
    uint32_t off_count;
} OutputTrace;

static void set_output(void *context, bool on) {
    OutputTrace *trace = context;
    trace->state = on;
    if (on) {
        ++trace->on_count;
    } else {
        ++trace->off_count;
    }
}

static TlDs18b20Rom make_rom(void) {
    TlDs18b20Rom rom = {{0x28U, 1U, 2U, 3U, 4U, 5U, 6U, 0U}};
    rom.bytes[7] = tl_ds18b20_crc8(rom.bytes, 7U);
    return rom;
}

static bool test_real_cycle_starts_pulse(void) {
    TlDs18b20Service service;
    TlOneWireBus bus;
    TlDs18b20Rom rom = make_rom();
    TlPollIndicator indicator;
    OutputTrace trace = {0};
    uint32_t now_ms = 0U;

    tl_onewire_fake_reset();
    CHECK(tl_onewire_fake_add(&rom, 400));
    bus = tl_onewire_fake_bus();
    CHECK(tl_ds18b20_init(&service, &bus, NULL, now_ms));
    tl_poll_indicator_init(&indicator, true, set_output, &trace);
    tl_ds18b20_set_cycle_started_callback(&service,
                                          tl_poll_indicator_cycle_started,
                                          &indicator);
    for (uint32_t attempt = 0U; attempt < 100U && trace.on_count == 0U; ++attempt) {
        tl_ds18b20_poll(&service, now_ms);
        tl_poll_indicator_poll(&indicator, now_ms);
        now_ms += 10U;
    }
    CHECK(trace.on_count == 1U);
    CHECK(trace.state);
    return true;
}

static bool test_pulse_turns_off_without_delay(void) {
    TlPollIndicator indicator;
    OutputTrace trace = {0};

    tl_poll_indicator_init(&indicator, true, set_output, &trace);
    tl_poll_indicator_cycle_started(&indicator, 1000U);
    CHECK(trace.state);
    tl_poll_indicator_poll(&indicator, 1099U);
    CHECK(trace.state);
    tl_poll_indicator_poll(&indicator, 1100U);
    CHECK(!trace.state);
    CHECK(trace.on_count == 1U && trace.off_count == 2U);
    return true;
}

static bool test_no_repeat_before_next_cycle(void) {
    TlPollIndicator indicator;
    OutputTrace trace = {0};

    tl_poll_indicator_init(&indicator, true, set_output, &trace);
    tl_poll_indicator_cycle_started(&indicator, 0U);
    tl_poll_indicator_poll(&indicator, 100U);
    tl_poll_indicator_poll(&indicator, 900U);
    CHECK(trace.on_count == 1U && !trace.state);
    tl_poll_indicator_cycle_started(&indicator, 1000U);
    CHECK(trace.on_count == 2U && trace.state);
    return true;
}

static bool test_counter_wrap(void) {
    TlPollIndicator indicator;
    OutputTrace trace = {0};

    tl_poll_indicator_init(&indicator, true, set_output, &trace);
    tl_poll_indicator_cycle_started(&indicator, UINT32_MAX - 49U);
    tl_poll_indicator_poll(&indicator, 49U);
    CHECK(trace.state);
    tl_poll_indicator_poll(&indicator, 50U);
    CHECK(!trace.state);
    return true;
}

static bool test_stop_forces_off(void) {
    TlPollIndicator indicator;
    OutputTrace trace = {0};

    tl_poll_indicator_init(&indicator, true, set_output, &trace);
    tl_poll_indicator_cycle_started(&indicator, 0U);
    tl_poll_indicator_stop(&indicator);
    CHECK(!trace.state);
    return true;
}

typedef bool (*TestFunction)(void);
typedef struct { const char *name; TestFunction run; } TestCase;

int main(void) {
    static const TestCase tests[] = {
        {"pulse starts with Convert T", test_real_cycle_starts_pulse},
        {"non-blocking 100 ms off", test_pulse_turns_off_without_delay},
        {"no repeat before next cycle", test_no_repeat_before_next_cycle},
        {"millisecond counter wrap", test_counter_wrap},
        {"stop forces LED off", test_stop_forces_off},
    };

    for (uint8_t index = 0U; index < sizeof(tests) / sizeof(tests[0]); ++index) {
        if (!tests[index].run()) {
            (void)printf("FAIL %s\n", tests[index].name);
            return 1;
        }
        (void)printf("PASS %s\n", tests[index].name);
    }
    return 0;
}
