#ifndef TL_RS485_H2_TEST_H
#define TL_RS485_H2_TEST_H

#include "rs485_transport.h"

#include <stdint.h>

/* Test-only framing.  It is deliberately unrelated to Galileosky or Modbus.
 * Requests: A6 59 | version | type=10 | sequence LE | payload length LE |
 * payload | CRC32 LE, where CRC covers bytes beginning with version.
 * Responses use type=90 and contain status, received length and a CRC32
 * calculated by STM32 over the received payload. */
enum {
    TL_RS485_H2_MARKER0 = 0xA6U,
    TL_RS485_H2_MARKER1 = 0x59U,
    TL_RS485_H2_VERSION = 1U,
    TL_RS485_H2_REQUEST = 0x10U,
    TL_RS485_H2_RESPONSE = 0x90U,
    TL_RS485_H2_STATUS_OK = 0U,
    TL_RS485_H2_MAX_PAYLOAD = 256U,
    TL_RS485_H2_RESPONSE_PAYLOAD_BYTES = 7U,
    TL_RS485_H2_RESPONSE_BYTES = 19U
};

typedef enum {
    TL_RS485_H2_WAIT_MARKER0 = 0,
    TL_RS485_H2_WAIT_MARKER1,
    TL_RS485_H2_WAIT_VERSION,
    TL_RS485_H2_WAIT_TYPE,
    TL_RS485_H2_WAIT_SEQUENCE0,
    TL_RS485_H2_WAIT_SEQUENCE1,
    TL_RS485_H2_WAIT_LENGTH0,
    TL_RS485_H2_WAIT_LENGTH1,
    TL_RS485_H2_WAIT_PAYLOAD,
    TL_RS485_H2_WAIT_CRC0,
    TL_RS485_H2_WAIT_CRC1,
    TL_RS485_H2_WAIT_CRC2,
    TL_RS485_H2_WAIT_CRC3
} TlRs485H2ParserState;

typedef struct {
    uint32_t bytes_consumed, valid_requests, responses_queued, response_queue_full;
    uint32_t bad_marker_or_header, bad_length, bad_crc;
} TlRs485H2Diagnostics;

typedef struct {
    TlRs485Transport *transport;
    uint8_t payload[TL_RS485_H2_MAX_PAYLOAD];
    uint16_t sequence, length, payload_used;
    uint32_t running_crc, received_crc;
    TlRs485H2ParserState state;
    TlRs485H2Diagnostics diagnostics;
} TlRs485H2Test;

void tl_rs485_h2_init(TlRs485H2Test *test, TlRs485Transport *transport);
void tl_rs485_h2_poll(TlRs485H2Test *test);
uint32_t tl_rs485_h2_crc32(const uint8_t *bytes, uint16_t length);
const TlRs485H2Diagnostics *tl_rs485_h2_diagnostics(const TlRs485H2Test *test);

#endif
