#ifndef TL_UTC_ARM_TRACE_H
#define TL_UTC_ARM_TRACE_H

#include <stdbool.h>
#include <stdint.h>

/* This trace exists solely in a UTC Setup commissioning image.  It records
 * one last ARM route, never initiates a command, and has no RTC/BKP access. */
enum {
    TL_UTC_ARM_TRACE_VERSION = 1U,
    TL_UTC_ARM_TRACE_EVENT_CAPACITY = 16U,
    TL_UTC_ARM_TRACE_FRAME_BYTES = 9U
};

typedef enum {
    TL_UTC_ARM_TRACE_NONE = 0U,
    TL_UTC_ARM_TRACE_RX_MATCH,
    TL_UTC_ARM_TRACE_PARSER,
    TL_UTC_ARM_TRACE_DISPATCH,
    TL_UTC_ARM_TRACE_SESSION,
    TL_UTC_ARM_TRACE_NONCE,
    TL_UTC_ARM_TRACE_TX_QUEUED,
    TL_UTC_ARM_TRACE_TX_STARTED,
    TL_UTC_ARM_TRACE_TX_COMPLETED,
    TL_UTC_ARM_TRACE_TX_START_ERROR,
    TL_UTC_ARM_TRACE_TX_ACK,
    TL_UTC_ARM_TRACE_TX_ACK_TIMEOUT
} TlUtcArmTraceStage;

typedef struct {
    uint32_t sequence;
    uint32_t timestamp_ms;
    uint16_t detail;
    uint8_t stage;
    uint8_t result;
} TlUtcArmTraceEvent;

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t attempts;
    uint32_t last_timestamp_ms;
    uint32_t nonce;
    uint32_t dropped;
    uint32_t overwritten;
    uint32_t event_sequence;
    uint8_t frame[TL_UTC_ARM_TRACE_FRAME_BYTES];
    uint8_t rx_match_length;
    uint8_t active;
    uint8_t tx_waiting_ack;
    uint8_t event_head;
    uint8_t event_count;
    uint8_t event_writing;
    TlUtcArmTraceEvent events[TL_UTC_ARM_TRACE_EVENT_CAPACITY];
} TlUtcArmTrace;

extern volatile TlUtcArmTrace tl_utc_arm_trace;

void tl_utc_arm_trace_reset(void);
void tl_utc_arm_trace_rx_byte(uint8_t byte, uint32_t timestamp_ms);
void tl_utc_arm_trace_parser(uint32_t timestamp_ms);
void tl_utc_arm_trace_dispatch(uint32_t timestamp_ms);
void tl_utc_arm_trace_session(uint8_t reply_code, uint32_t nonce,
                              uint32_t timestamp_ms);
void tl_utc_arm_trace_tx_queued(uint8_t step, uint16_t length,
                                uint32_t timestamp_ms);
void tl_utc_arm_trace_tx_started(uint8_t step, uint16_t length,
                                 uint32_t timestamp_ms);
void tl_utc_arm_trace_tx_completed(uint32_t timestamp_ms);
void tl_utc_arm_trace_tx_start_error(uint8_t status, uint32_t timestamp_ms);
void tl_utc_arm_trace_tx_ack(bool accepted, uint32_t timestamp_ms);

#endif /* TL_UTC_ARM_TRACE_H */
