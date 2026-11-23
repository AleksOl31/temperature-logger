#include "rs485_h2_test.h"

#include <string.h>

#define TL_RS485_H2_CRC_INIT UINT32_C(0xFFFFFFFF)
#define TL_RS485_H2_CRC_XOROUT UINT32_C(0xFFFFFFFF)

static uint32_t crc_add(uint32_t crc, uint8_t byte) {
    crc ^= byte;
    for (uint8_t bit = 0U; bit < 8U; ++bit)
        crc = (crc & 1U) != 0U ? (crc >> 1U) ^ 0xEDB88320U : crc >> 1U;
    return crc;
}

uint32_t tl_rs485_h2_crc32(const uint8_t *bytes, uint16_t length) {
    uint32_t crc = TL_RS485_H2_CRC_INIT;
    if (bytes == NULL && length != 0U) return 0U;
    for (uint16_t index = 0U; index < length; ++index) crc = crc_add(crc, bytes[index]);
    return crc ^ TL_RS485_H2_CRC_XOROUT;
}

static void reset_parser(TlRs485H2Test *test) {
    test->sequence = 0U;
    test->length = 0U;
    test->payload_used = 0U;
    test->running_crc = TL_RS485_H2_CRC_INIT;
    test->received_crc = 0U;
    test->state = TL_RS485_H2_WAIT_MARKER0;
}

static void resync(TlRs485H2Test *test, uint8_t byte) {
    reset_parser(test);
    if (byte == TL_RS485_H2_MARKER0) test->state = TL_RS485_H2_WAIT_MARKER1;
}

static void queue_response(TlRs485H2Test *test) {
    uint8_t response[TL_RS485_H2_RESPONSE_BYTES];
    uint32_t payload_crc = tl_rs485_h2_crc32(test->payload, test->length);
    uint32_t frame_crc;
    uint16_t index = 0U;

    response[index++] = TL_RS485_H2_MARKER0;
    response[index++] = TL_RS485_H2_MARKER1;
    response[index++] = TL_RS485_H2_VERSION;
    response[index++] = TL_RS485_H2_RESPONSE;
    response[index++] = (uint8_t)(test->sequence & 0xFFU);
    response[index++] = (uint8_t)(test->sequence >> 8U);
    response[index++] = TL_RS485_H2_RESPONSE_PAYLOAD_BYTES;
    response[index++] = 0U;
    response[index++] = TL_RS485_H2_STATUS_OK;
    response[index++] = (uint8_t)(test->length & 0xFFU);
    response[index++] = (uint8_t)(test->length >> 8U);
    response[index++] = (uint8_t)(payload_crc & 0xFFU);
    response[index++] = (uint8_t)(payload_crc >> 8U);
    response[index++] = (uint8_t)(payload_crc >> 16U);
    response[index++] = (uint8_t)(payload_crc >> 24U);
    frame_crc = tl_rs485_h2_crc32(&response[2], (uint16_t)(index - 2U));
    response[index++] = (uint8_t)(frame_crc & 0xFFU);
    response[index++] = (uint8_t)(frame_crc >> 8U);
    response[index++] = (uint8_t)(frame_crc >> 16U);
    response[index++] = (uint8_t)(frame_crc >> 24U);

    if (tl_rs485_transport_enqueue(test->transport, response, index)) ++test->diagnostics.responses_queued;
    else ++test->diagnostics.response_queue_full;
}

static void consume(TlRs485H2Test *test, uint8_t byte) {
    ++test->diagnostics.bytes_consumed;
    switch (test->state) {
    case TL_RS485_H2_WAIT_MARKER0:
        if (byte == TL_RS485_H2_MARKER0) test->state = TL_RS485_H2_WAIT_MARKER1;
        break;
    case TL_RS485_H2_WAIT_MARKER1:
        if (byte == TL_RS485_H2_MARKER1) test->state = TL_RS485_H2_WAIT_VERSION;
        else { ++test->diagnostics.bad_marker_or_header; resync(test, byte); }
        break;
    case TL_RS485_H2_WAIT_VERSION:
        if (byte == TL_RS485_H2_VERSION) {
            test->running_crc = crc_add(TL_RS485_H2_CRC_INIT, byte);
            test->state = TL_RS485_H2_WAIT_TYPE;
        } else { ++test->diagnostics.bad_marker_or_header; resync(test, byte); }
        break;
    case TL_RS485_H2_WAIT_TYPE:
        if (byte == TL_RS485_H2_REQUEST) {
            test->running_crc = crc_add(test->running_crc, byte);
            test->state = TL_RS485_H2_WAIT_SEQUENCE0;
        } else { ++test->diagnostics.bad_marker_or_header; resync(test, byte); }
        break;
    case TL_RS485_H2_WAIT_SEQUENCE0:
        test->sequence = byte; test->running_crc = crc_add(test->running_crc, byte);
        test->state = TL_RS485_H2_WAIT_SEQUENCE1;
        break;
    case TL_RS485_H2_WAIT_SEQUENCE1:
        test->sequence |= (uint16_t)byte << 8U; test->running_crc = crc_add(test->running_crc, byte);
        test->state = TL_RS485_H2_WAIT_LENGTH0;
        break;
    case TL_RS485_H2_WAIT_LENGTH0:
        test->length = byte; test->running_crc = crc_add(test->running_crc, byte);
        test->state = TL_RS485_H2_WAIT_LENGTH1;
        break;
    case TL_RS485_H2_WAIT_LENGTH1:
        test->length |= (uint16_t)byte << 8U;
        test->running_crc = crc_add(test->running_crc, byte);
        if (test->length > TL_RS485_H2_MAX_PAYLOAD) {
            ++test->diagnostics.bad_length; resync(test, byte);
        } else if (test->length == 0U) test->state = TL_RS485_H2_WAIT_CRC0;
        else test->state = TL_RS485_H2_WAIT_PAYLOAD;
        break;
    case TL_RS485_H2_WAIT_PAYLOAD:
        test->payload[test->payload_used++] = byte;
        test->running_crc = crc_add(test->running_crc, byte);
        if (test->payload_used == test->length) test->state = TL_RS485_H2_WAIT_CRC0;
        break;
    case TL_RS485_H2_WAIT_CRC0:
        test->received_crc = byte; test->state = TL_RS485_H2_WAIT_CRC1; break;
    case TL_RS485_H2_WAIT_CRC1:
        test->received_crc |= (uint32_t)byte << 8U; test->state = TL_RS485_H2_WAIT_CRC2; break;
    case TL_RS485_H2_WAIT_CRC2:
        test->received_crc |= (uint32_t)byte << 16U; test->state = TL_RS485_H2_WAIT_CRC3; break;
    case TL_RS485_H2_WAIT_CRC3:
        test->received_crc |= (uint32_t)byte << 24U;
        if ((test->running_crc ^ TL_RS485_H2_CRC_XOROUT) == test->received_crc) {
            ++test->diagnostics.valid_requests;
            queue_response(test);
        } else ++test->diagnostics.bad_crc;
        reset_parser(test);
        break;
    default:
        reset_parser(test);
        break;
    }
}

void tl_rs485_h2_init(TlRs485H2Test *test, TlRs485Transport *transport) {
    if (test == NULL) return;
    memset(test, 0, sizeof(*test));
    test->transport = transport;
    reset_parser(test);
}

void tl_rs485_h2_poll(TlRs485H2Test *test) {
    uint8_t bytes[64];
    size_t count;
    if (test == NULL || test->transport == NULL) return;
    do {
        count = tl_rs485_transport_read(test->transport, bytes, sizeof(bytes));
        for (size_t index = 0U; index < count; ++index) consume(test, bytes[index]);
    } while (count == sizeof(bytes));
}

const TlRs485H2Diagnostics *tl_rs485_h2_diagnostics(const TlRs485H2Test *test) {
    return test == NULL ? NULL : &test->diagnostics;
}
