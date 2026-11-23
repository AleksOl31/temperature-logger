#include "rs485_h2_test.h"

#include <assert.h>
#include <string.h>

typedef struct {
    uint8_t last_tx[TL_RS485_TX_MAX_BYTES];
    uint16_t last_length;
    uint32_t tx_calls;
    bool direction_tx;
} Mock;

static void direction(void *context, bool transmit) { ((Mock *)context)->direction_tx = transmit; }
static TlRs485PortStatus start_tx(void *context, const uint8_t *bytes, uint16_t length) {
    Mock *mock = context;
    ++mock->tx_calls; mock->last_length = length; memcpy(mock->last_tx, bytes, length);
    return TL_RS485_PORT_OK;
}
static TlRs485PortStatus start_rx(void *context) { (void)context; return TL_RS485_PORT_OK; }
static TlRs485PortStatus abort_tx(void *context) { (void)context; return TL_RS485_PORT_OK; }

static void init(TlRs485Transport *transport, TlRs485H2Test *test, Mock *mock) {
    TlRs485Port port = { mock, direction, start_tx, start_rx, abort_tx };
    memset(mock, 0, sizeof(*mock));
    tl_rs485_transport_init(transport, &port, 0U, TL_RS485_DEFAULT_BAUD);
    tl_rs485_transport_poll(transport, 0U);
    tl_rs485_h2_init(test, transport);
}

static uint16_t request(uint8_t *out, uint16_t sequence, const uint8_t *payload,
                        uint16_t length, bool correct_crc) {
    uint16_t index = 0U; uint32_t crc;
    out[index++] = TL_RS485_H2_MARKER0; out[index++] = TL_RS485_H2_MARKER1;
    out[index++] = TL_RS485_H2_VERSION; out[index++] = TL_RS485_H2_REQUEST;
    out[index++] = (uint8_t)sequence; out[index++] = (uint8_t)(sequence >> 8U);
    out[index++] = (uint8_t)length; out[index++] = (uint8_t)(length >> 8U);
    if (length != 0U) { memcpy(&out[index], payload, length); index = (uint16_t)(index + length); }
    crc = tl_rs485_h2_crc32(&out[2], (uint16_t)(index - 2U));
    if (!correct_crc) crc ^= 1U;
    out[index++] = (uint8_t)crc; out[index++] = (uint8_t)(crc >> 8U);
    out[index++] = (uint8_t)(crc >> 16U); out[index++] = (uint8_t)(crc >> 24U);
    return index;
}

static void feed(TlRs485Transport *transport, TlRs485H2Test *test, const uint8_t *bytes,
                 uint16_t length) {
    for (uint16_t index = 0U; index < length; ++index) {
        tl_rs485_transport_rx_byte(transport, bytes[index]);
        tl_rs485_h2_poll(test);
    }
}

static void start_response(TlRs485Transport *transport, Mock *mock) {
    tl_rs485_transport_poll(transport, 10U);
    assert(mock->direction_tx);
    tl_rs485_transport_poll(transport, 12U);
    assert(mock->tx_calls == 1U);
}

static void test_valid_partial_and_binary(void) {
    TlRs485Transport transport; TlRs485H2Test test; Mock mock;
    uint8_t frame[2U + 1U + 1U + 2U + 2U + TL_RS485_H2_MAX_PAYLOAD + 4U];
    const uint8_t payload[] = { 0x00U, 0xFFU, 0xA6U, 0x59U, 0x42U };
    uint16_t length;
    init(&transport, &test, &mock);
    length = request(frame, 0x1234U, payload, sizeof(payload), true);
    feed(&transport, &test, frame, 3U); /* deliberately partial */
    assert(mock.tx_calls == 0U && tl_rs485_h2_diagnostics(&test)->valid_requests == 0U);
    feed(&transport, &test, &frame[3], (uint16_t)(length - 3U));
    assert(tl_rs485_h2_diagnostics(&test)->valid_requests == 1U);
    start_response(&transport, &mock);
    assert(mock.last_length == TL_RS485_H2_RESPONSE_BYTES);
    assert(mock.last_tx[0] == TL_RS485_H2_MARKER0 && mock.last_tx[1] == TL_RS485_H2_MARKER1);
    assert(mock.last_tx[3] == TL_RS485_H2_RESPONSE && mock.last_tx[4] == 0x34U &&
           mock.last_tx[5] == 0x12U && mock.last_tx[8] == TL_RS485_H2_STATUS_OK &&
           mock.last_tx[9] == sizeof(payload) && mock.last_tx[10] == 0U);
    assert(tl_rs485_h2_crc32(payload, sizeof(payload)) ==
           ((uint32_t)mock.last_tx[11] | ((uint32_t)mock.last_tx[12] << 8U) |
            ((uint32_t)mock.last_tx[13] << 16U) | ((uint32_t)mock.last_tx[14] << 24U)));
    assert(tl_rs485_h2_crc32(&mock.last_tx[2], 13U) ==
           ((uint32_t)mock.last_tx[15] | ((uint32_t)mock.last_tx[16] << 8U) |
            ((uint32_t)mock.last_tx[17] << 16U) | ((uint32_t)mock.last_tx[18] << 24U)));
}

static void test_max_crc_bad_length_and_resync(void) {
    TlRs485Transport transport; TlRs485H2Test test; Mock mock;
    uint8_t frame[2U + 1U + 1U + 2U + 2U + TL_RS485_H2_MAX_PAYLOAD + 4U];
    uint8_t payload[TL_RS485_H2_MAX_PAYLOAD]; uint16_t length;
    for (uint16_t index = 0U; index < sizeof(payload); ++index) payload[index] = (uint8_t)index;
    init(&transport, &test, &mock);
    length = request(frame, 1U, payload, sizeof(payload), true);
    feed(&transport, &test, frame, length);
    assert(tl_rs485_h2_diagnostics(&test)->valid_requests == 1U);
    /* Complete first response and prove that another request can follow. */
    start_response(&transport, &mock);
    tl_rs485_transport_tx_complete(&transport, 20U); tl_rs485_transport_poll(&transport, 20U);
    length = request(frame, 2U, payload, 1U, false);
    feed(&transport, &test, frame, length);
    assert(tl_rs485_h2_diagnostics(&test)->bad_crc == 1U);
    assert(tl_rs485_h2_diagnostics(&test)->valid_requests == 1U);
    {
        const uint8_t invalid_length[] = { 0xA6U, 0x59U, 1U, 0x10U, 0U, 0U, 1U, 1U };
        feed(&transport, &test, invalid_length, sizeof(invalid_length));
    }
    assert(tl_rs485_h2_diagnostics(&test)->bad_length == 1U);
    length = request(frame, 3U, payload, 1U, true);
    feed(&transport, &test, frame, length);
    assert(tl_rs485_h2_diagnostics(&test)->valid_requests == 2U);
}

static void test_response_queue_overflow_is_bounded(void) {
    TlRs485Transport transport; TlRs485H2Test test; Mock mock;
    uint8_t frame[32]; const uint8_t payload[] = { 0x00U, 0xFFU };
    init(&transport, &test, &mock);
    /* Four replies fit the fixed transport queue; the fifth is rejected and
       recorded without allocating or blocking the parser/main loop. */
    for (uint16_t sequence = 0U; sequence < TL_RS485_TX_QUEUE_DEPTH + 1U; ++sequence) {
        uint16_t length = request(frame, sequence, payload, sizeof(payload), true);
        feed(&transport, &test, frame, length);
    }
    assert(tl_rs485_h2_diagnostics(&test)->valid_requests == TL_RS485_TX_QUEUE_DEPTH + 1U);
    assert(tl_rs485_h2_diagnostics(&test)->responses_queued == TL_RS485_TX_QUEUE_DEPTH);
    assert(tl_rs485_h2_diagnostics(&test)->response_queue_full == 1U);
    assert(tl_rs485_transport_diagnostics(&transport)->tx_queue_overflow == 1U);
}

int main(void) {
    const uint8_t check[] = { '1', '2', '3', '4', '5', '6', '7', '8', '9' };
    assert(tl_rs485_h2_crc32(check, sizeof(check)) == 0xCBF43926U);
    test_valid_partial_and_binary();
    test_max_crc_bad_length_and_resync();
    test_response_queue_overflow_is_bounded();
    return 0;
}
