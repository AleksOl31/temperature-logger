#include "utc_arm_trace.h"

#include "utc_service.h"

#include <string.h>

#ifndef TL_ENABLE_UTC_SETUP_COMMISSIONING
#define TL_ENABLE_UTC_SETUP_COMMISSIONING 0
#endif

#if TL_ENABLE_UTC_SETUP_COMMISSIONING
volatile TlUtcArmTrace tl_utc_arm_trace;
static const uint8_t tl_utc_arm_frame[TL_UTC_ARM_TRACE_FRAME_BYTES] = {
    'U', 'T', 'C', ',', 'A', 'R', 'M', '\r', '\n'
};
static uint8_t tl_utc_arm_match_length;

static void tl_utc_arm_trace_event(TlUtcArmTraceStage stage, uint8_t result,
                                   uint16_t detail, uint32_t timestamp_ms) {
    volatile TlUtcArmTraceEvent *event;
    uint32_t sequence;
    if (tl_utc_arm_trace.event_writing != 0U) {
        ++tl_utc_arm_trace.dropped;
        return;
    }
    tl_utc_arm_trace.event_writing = 1U;
    event = &tl_utc_arm_trace.events[tl_utc_arm_trace.event_head];
    sequence = tl_utc_arm_trace.event_sequence + 2U;
    if (sequence == 0U) sequence = 2U;
    event->sequence = sequence - 1U;
    event->timestamp_ms = timestamp_ms;
    event->detail = detail;
    event->stage = (uint8_t)stage;
    event->result = result;
    event->sequence = sequence;
    tl_utc_arm_trace.event_sequence = sequence;
    tl_utc_arm_trace.event_head = (uint8_t)((tl_utc_arm_trace.event_head + 1U) %
                                             TL_UTC_ARM_TRACE_EVENT_CAPACITY);
    if (tl_utc_arm_trace.event_count < TL_UTC_ARM_TRACE_EVENT_CAPACITY) {
        ++tl_utc_arm_trace.event_count;
    } else {
        ++tl_utc_arm_trace.overwritten;
    }
    tl_utc_arm_trace.last_timestamp_ms = timestamp_ms;
    tl_utc_arm_trace.event_writing = 0U;
}

static void tl_utc_arm_trace_begin(uint32_t timestamp_ms) {
    uint32_t attempts = tl_utc_arm_trace.attempts + 1U;
    if (attempts == 0U) attempts = 1U;
    memset((void *)&tl_utc_arm_trace, 0, sizeof(tl_utc_arm_trace));
    tl_utc_arm_trace.magic = UINT32_C(0x41524D54); /* "ARMT" */
    tl_utc_arm_trace.version = TL_UTC_ARM_TRACE_VERSION;
    tl_utc_arm_trace.attempts = attempts;
    memcpy((void *)tl_utc_arm_trace.frame, tl_utc_arm_frame, sizeof(tl_utc_arm_frame));
    tl_utc_arm_trace.rx_match_length = TL_UTC_ARM_TRACE_FRAME_BYTES;
    tl_utc_arm_trace.active = 1U;
    tl_utc_arm_trace_event(TL_UTC_ARM_TRACE_RX_MATCH, 0U,
                           TL_UTC_ARM_TRACE_FRAME_BYTES, timestamp_ms);
}

void tl_utc_arm_trace_reset(void) {
    memset((void *)&tl_utc_arm_trace, 0, sizeof(tl_utc_arm_trace));
    tl_utc_arm_trace.magic = UINT32_C(0x41524D54);
    tl_utc_arm_trace.version = TL_UTC_ARM_TRACE_VERSION;
    tl_utc_arm_match_length = 0U;
}

void tl_utc_arm_trace_rx_byte(uint8_t byte, uint32_t timestamp_ms) {
    if (byte == tl_utc_arm_frame[tl_utc_arm_match_length]) {
        ++tl_utc_arm_match_length;
        if (tl_utc_arm_match_length == TL_UTC_ARM_TRACE_FRAME_BYTES) {
            tl_utc_arm_trace_begin(timestamp_ms);
            tl_utc_arm_match_length = 0U;
        }
    } else {
        tl_utc_arm_match_length = byte == tl_utc_arm_frame[0] ? 1U : 0U;
    }
}

void tl_utc_arm_trace_parser(uint32_t timestamp_ms) {
    if (tl_utc_arm_trace.active == 0U) tl_utc_arm_trace_begin(timestamp_ms);
    tl_utc_arm_trace_event(TL_UTC_ARM_TRACE_PARSER, 0U, 0U, timestamp_ms);
}

void tl_utc_arm_trace_dispatch(uint32_t timestamp_ms) {
    if (tl_utc_arm_trace.active != 0U) {
        tl_utc_arm_trace_event(TL_UTC_ARM_TRACE_DISPATCH, 0U, 0U, timestamp_ms);
    }
}

void tl_utc_arm_trace_session(uint8_t reply_code, uint32_t nonce,
                              uint32_t timestamp_ms) {
    if (tl_utc_arm_trace.active == 0U) return;
    tl_utc_arm_trace_event(TL_UTC_ARM_TRACE_SESSION, reply_code, 0U, timestamp_ms);
    if (reply_code == (uint8_t)TL_UTC_SERVICE_REPLY_ARMED && nonce != 0U) {
        tl_utc_arm_trace.nonce = nonce;
        tl_utc_arm_trace_event(TL_UTC_ARM_TRACE_NONCE, 0U, 0U, timestamp_ms);
    }
}

void tl_utc_arm_trace_tx_queued(uint8_t step, uint16_t length,
                                uint32_t timestamp_ms) {
    if (tl_utc_arm_trace.active != 0U) {
        tl_utc_arm_trace_event(TL_UTC_ARM_TRACE_TX_QUEUED, step, length, timestamp_ms);
    }
}

void tl_utc_arm_trace_tx_started(uint8_t step, uint16_t length,
                                 uint32_t timestamp_ms) {
    if (tl_utc_arm_trace.active != 0U) {
        tl_utc_arm_trace.tx_waiting_ack = 1U;
        tl_utc_arm_trace_event(TL_UTC_ARM_TRACE_TX_STARTED, step, length, timestamp_ms);
    }
}

void tl_utc_arm_trace_tx_completed(uint32_t timestamp_ms) {
    if (tl_utc_arm_trace.tx_waiting_ack != 0U) {
        tl_utc_arm_trace_event(TL_UTC_ARM_TRACE_TX_COMPLETED, 0U, 0U, timestamp_ms);
    }
}

void tl_utc_arm_trace_tx_start_error(uint8_t status, uint32_t timestamp_ms) {
    if (tl_utc_arm_trace.active != 0U) {
        tl_utc_arm_trace_event(TL_UTC_ARM_TRACE_TX_START_ERROR, status, 0U, timestamp_ms);
    }
}

void tl_utc_arm_trace_tx_ack(bool accepted, uint32_t timestamp_ms) {
    if (tl_utc_arm_trace.tx_waiting_ack != 0U) {
        tl_utc_arm_trace_event(accepted ? TL_UTC_ARM_TRACE_TX_ACK :
                               TL_UTC_ARM_TRACE_TX_ACK_TIMEOUT,
                               0U, 0U, timestamp_ms);
        tl_utc_arm_trace.tx_waiting_ack = 0U;
    }
}
#else
void tl_utc_arm_trace_reset(void) {}
void tl_utc_arm_trace_rx_byte(uint8_t byte, uint32_t timestamp_ms) {
    (void)byte; (void)timestamp_ms;
}
void tl_utc_arm_trace_parser(uint32_t timestamp_ms) {(void)timestamp_ms;}
void tl_utc_arm_trace_dispatch(uint32_t timestamp_ms) {(void)timestamp_ms;}
void tl_utc_arm_trace_session(uint8_t code, uint32_t nonce, uint32_t timestamp_ms) {
    (void)code; (void)nonce; (void)timestamp_ms;
}
void tl_utc_arm_trace_tx_queued(uint8_t step, uint16_t length, uint32_t timestamp_ms) {
    (void)step; (void)length; (void)timestamp_ms;
}
void tl_utc_arm_trace_tx_started(uint8_t step, uint16_t length, uint32_t timestamp_ms) {
    (void)step; (void)length; (void)timestamp_ms;
}
void tl_utc_arm_trace_tx_completed(uint32_t timestamp_ms) {(void)timestamp_ms;}
void tl_utc_arm_trace_tx_start_error(uint8_t status, uint32_t timestamp_ms) {
    (void)status; (void)timestamp_ms;
}
void tl_utc_arm_trace_tx_ack(bool accepted, uint32_t timestamp_ms) {
    (void)accepted; (void)timestamp_ms;
}
#endif
