#include "utc_arm_trace.h"

#include <assert.h>

static void send_arm(uint32_t timestamp) {
    static const uint8_t command[] = {'U', 'T', 'C', ',', 'A', 'R', 'M', '\r', '\n'};
    for (unsigned int index = 0U; index < sizeof(command); ++index) {
        tl_utc_arm_trace_rx_byte(command[index], timestamp + index);
    }
}

int main(void) {
    tl_utc_arm_trace_reset();
    assert(tl_utc_arm_trace.magic == UINT32_C(0x41524D54));
    send_arm(100U);
    assert(tl_utc_arm_trace.attempts == 1U && tl_utc_arm_trace.active == 1U);
    assert(tl_utc_arm_trace.rx_match_length == TL_UTC_ARM_TRACE_FRAME_BYTES);
    assert(tl_utc_arm_trace.events[0].stage == TL_UTC_ARM_TRACE_RX_MATCH);
    tl_utc_arm_trace_parser(200U);
    tl_utc_arm_trace_dispatch(201U);
    tl_utc_arm_trace_session(1U, 123456U, 202U);
    tl_utc_arm_trace_tx_queued(0U, 24U, 203U);
    tl_utc_arm_trace_tx_started(0U, 24U, 204U);
    tl_utc_arm_trace_tx_completed(205U);
    tl_utc_arm_trace_tx_ack(true, 206U);
    tl_utc_arm_trace_tx_ack(false, 207U);
    assert(tl_utc_arm_trace.nonce == 123456U);
    assert(tl_utc_arm_trace.tx_waiting_ack == 0U);
    assert(tl_utc_arm_trace.event_count == 9U);
    send_arm(300U);
    assert(tl_utc_arm_trace.attempts == 2U && tl_utc_arm_trace.event_count == 1U);
    assert(tl_utc_arm_trace.events[0].stage == TL_UTC_ARM_TRACE_RX_MATCH);
    return 0;
}
