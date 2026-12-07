#include "nextion_stm32.h"

#include "channel_model.h"
#include "hal_uart_mock.h"

#include <assert.h>
#include <string.h>

typedef struct {
    TlDs18b20Service sensors;
    TlChannelModel channels;
} TestContext;

static void finish_active_tx(void) {
    assert(tl_hal_uart_mock.tx_active);
    tl_hal_uart_mock.tx_active = false;
    tl_nextion_stm32_tx_complete();
}

static void deliver_ack(void) {
    static const uint8_t ack[] = {0x01U, 0xFFU, 0xFFU, 0xFFU};
    for (size_t index = 0U; index < sizeof(ack); ++index) {
        tl_hal_mock_deliver_byte(ack[index]);
    }
}

static bool last_tx_starts_with(const char *prefix) {
    size_t length = strlen(prefix);
    return tl_hal_uart_mock.last_tx_size >= length &&
           memcmp(tl_hal_uart_mock.last_tx, prefix, length) == 0;
}

int main(void) {
    TestContext context;
    TlRtcCalendar calendar = {2028U, 2U, 29U, 4U, 23U, 59U, 58U};
    static const uint8_t clock_page[] = {0x66U, 0x04U, 0xFFU, 0xFFU, 0xFFU};
    bool year_seen = false;
    bool month_seen = false;
    bool day_seen = false;
    bool hour_seen = false;
    bool minute_seen = false;
    bool valid_seen = false;
    bool sequence_seen = false;

    memset(&context, 0, sizeof(context));
    tl_channel_model_init(&context.channels);
    tl_hal_mock_reset();
    tl_nextion_stm32_init(&context.sensors, NULL, &context.channels, 0U);
    for (size_t index = 0U; index < sizeof(clock_page); ++index) {
        tl_hal_mock_deliver_byte(clock_page[index]);
    }
    tl_nextion_stm32_poll(&context.sensors, 0U);
    tl_nextion_stm32_publish_utc_clock(&calendar, TL_RTC_TRUST_UNTRUSTED, true, 0U);

    for (uint32_t now_ms = 1U; now_ms < 200U && !sequence_seen; ++now_ms) {
        if (tl_hal_uart_mock.tx_active) {
            year_seen = year_seen || last_tx_starts_with("clock.utcyearin.val=2028");
            month_seen = month_seen || last_tx_starts_with("clock.utcmonthin.val=2");
            day_seen = day_seen || last_tx_starts_with("clock.utcdayin.val=29");
            hour_seen = hour_seen || last_tx_starts_with("clock.utchourin.val=23");
            minute_seen = minute_seen || last_tx_starts_with("clock.utcminutein.val=59");
            valid_seen = valid_seen || last_tx_starts_with("clock.utcvalidin.val=1");
            sequence_seen = sequence_seen || last_tx_starts_with("clock.utcseq.val=1");
            finish_active_tx();
            deliver_ack();
        }
        tl_nextion_stm32_poll(&context.sensors, now_ms);
    }
    assert(year_seen && month_seen && day_seen && hour_seen && minute_seen &&
           valid_seen && sequence_seen);
    return 0;
}
