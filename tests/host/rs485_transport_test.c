#include "rs485_transport.h"

#include <assert.h>
#include <stdint.h>
#include <string.h>

typedef struct {
    TlRs485PortStatus tx_result, rx_result, abort_result;
    uint32_t tx_calls, rx_calls, abort_calls, direction_calls;
    bool direction_tx;
    uint8_t last_tx[TL_RS485_TX_MAX_BYTES];
    uint16_t last_length;
} MockPort;

static void direction(void *context, bool transmit) {
    MockPort *mock = context;
    ++mock->direction_calls;
    mock->direction_tx = transmit;
}
static TlRs485PortStatus start_tx(void *context, const uint8_t *bytes, uint16_t length) {
    MockPort *mock = context;
    ++mock->tx_calls;
    mock->last_length = length;
    memcpy(mock->last_tx, bytes, length);
    return mock->tx_result;
}
static TlRs485PortStatus start_rx(void *context) {
    MockPort *mock = context;
    ++mock->rx_calls;
    return mock->rx_result;
}
static TlRs485PortStatus abort_tx(void *context) {
    MockPort *mock = context;
    ++mock->abort_calls;
    return mock->abort_result;
}
static TlRs485Port port(MockPort *mock) {
    const TlRs485Port result = { mock, direction, start_tx, start_rx, abort_tx };
    return result;
}
static void start(TlRs485Transport *transport, MockPort *mock, uint32_t now) {
    memset(mock, 0, sizeof(*mock));
    mock->tx_result = mock->rx_result = mock->abort_result = TL_RS485_PORT_OK;
    TlRs485Port mock_port = port(mock);
    tl_rs485_transport_init(transport, &mock_port, now, TL_RS485_DEFAULT_BAUD);
    tl_rs485_transport_poll(transport, now);
    assert(tl_rs485_transport_state(transport) == TL_RS485_IDLE_RX);
    assert(!mock->direction_tx && mock->rx_calls == 1U);
}
static void begin_tx(TlRs485Transport *transport, MockPort *mock, const uint8_t *bytes,
                     uint16_t length, uint32_t now) {
    uint32_t tx_calls_before = mock->tx_calls;
    assert(tl_rs485_transport_enqueue(transport, bytes, length));
    tl_rs485_transport_poll(transport, now);
    assert(tl_rs485_transport_state(transport) == TL_RS485_PREPARE_TX && mock->direction_tx);
    tl_rs485_transport_poll(transport, now + TL_RS485_TX_ENABLE_SETTLE_US - 1U);
    assert(mock->tx_calls == tx_calls_before); /* Driver is not enabled for zero time. */
    tl_rs485_transport_poll(transport, now + TL_RS485_TX_ENABLE_SETTLE_US);
}

static void test_tx_and_queue(void) {
    TlRs485Transport transport; MockPort mock; const uint8_t one[] = { 0x00, 0xFF, 0x42 };
    const uint8_t two[] = { 0x11 };
    start(&transport, &mock, 10U);
    begin_tx(&transport, &mock, one, sizeof(one), 20U);
    assert(mock.tx_calls == 1U && mock.last_length == sizeof(one) &&
           memcmp(mock.last_tx, one, sizeof(one)) == 0);
    assert(tl_rs485_transport_state(&transport) == TL_RS485_WAIT_TX_COMPLETE);
    tl_rs485_transport_tx_complete(&transport, 30U);
    assert(mock.direction_tx); /* TC callback only schedules the direction change. */
    tl_rs485_transport_poll(&transport, 30U);
    assert(!mock.direction_tx && tl_rs485_transport_state(&transport) == TL_RS485_IDLE_RX);
    assert(tl_rs485_transport_diagnostics(&transport)->tx_completed == 1U);

    assert(tl_rs485_transport_enqueue(&transport, one, sizeof(one)));
    assert(tl_rs485_transport_enqueue(&transport, two, sizeof(two)));
    tl_rs485_transport_poll(&transport, 40U);
    tl_rs485_transport_poll(&transport, 42U);
    tl_rs485_transport_tx_complete(&transport, 50U);
    tl_rs485_transport_poll(&transport, 50U);
    assert(mock.direction_tx && tl_rs485_transport_state(&transport) == TL_RS485_PREPARE_TX);
    tl_rs485_transport_poll(&transport, 52U);
    assert(mock.tx_calls == 3U);
    tl_rs485_transport_tx_complete(&transport, 60U);
    tl_rs485_transport_poll(&transport, 60U);
    assert(tl_rs485_transport_diagnostics(&transport)->tx_completed == 3U);
}

static void test_queue_and_tx_failures(void) {
    TlRs485Transport transport; MockPort mock; uint8_t byte = 1U;
    start(&transport, &mock, 0U);
    for (unsigned i = 0U; i < TL_RS485_TX_QUEUE_DEPTH; ++i) assert(tl_rs485_transport_enqueue(&transport, &byte, 1U));
    assert(!tl_rs485_transport_enqueue(&transport, &byte, 1U));
    assert(tl_rs485_transport_diagnostics(&transport)->tx_queue_overflow == 1U);

    transport.tx_head = transport.tx_tail = transport.tx_count = 0U;
    mock.tx_result = TL_RS485_PORT_BUSY;
    begin_tx(&transport, &mock, &byte, 1U, 10U);
    assert(tl_rs485_transport_diagnostics(&transport)->hal_tx_start_busy == 1U);
    mock.tx_result = TL_RS485_PORT_OK;
    tl_rs485_transport_poll(&transport, 12U);
    assert(tl_rs485_transport_state(&transport) == TL_RS485_WAIT_TX_COMPLETE);
    tl_rs485_transport_tx_complete(&transport, 13U);
    tl_rs485_transport_poll(&transport, 13U);

    mock.tx_result = TL_RS485_PORT_ERROR;
    begin_tx(&transport, &mock, &byte, 1U, 20U);
    assert(tl_rs485_transport_diagnostics(&transport)->hal_tx_start_errors == 1U);
    tl_rs485_transport_poll(&transport, 21U);
    assert(!mock.direction_tx && tl_rs485_transport_diagnostics(&transport)->tx_failed == 1U);
}

static void test_rx_and_recovery(void) {
    TlRs485Transport transport; MockPort mock; uint8_t out[TL_RS485_RX_BUFFER_BYTES];
    start(&transport, &mock, 0U);
    tl_rs485_transport_rx_byte(&transport, 0x10U);
    tl_rs485_transport_rx_byte(&transport, 0x11U);
    tl_rs485_transport_poll(&transport, 1U);
    assert(mock.rx_calls == 2U && tl_rs485_transport_read(&transport, out, sizeof(out)) == 2U &&
           out[0] == 0x10U && out[1] == 0x11U);
    for (unsigned i = 0U; i < TL_RS485_RX_BUFFER_BYTES; ++i) tl_rs485_transport_rx_byte(&transport, (uint8_t)i);
    assert(tl_rs485_transport_diagnostics(&transport)->rx_buffer_overflow == 1U);

    tl_rs485_transport_uart_error(&transport, 0x0FU);
    tl_rs485_transport_poll(&transport, 2U);
    assert(tl_rs485_transport_state(&transport) == TL_RS485_ERROR_RECOVERY);
    assert(mock.rx_calls == 2U); /* no rearm before abort/recovery completion */
    tl_rs485_transport_rx_recovery_complete(&transport, true);
    tl_rs485_transport_poll(&transport, 3U);
    assert(tl_rs485_transport_diagnostics(&transport)->uart_ore == 1U &&
           tl_rs485_transport_diagnostics(&transport)->uart_fe == 1U &&
           tl_rs485_transport_diagnostics(&transport)->uart_ne == 1U &&
           tl_rs485_transport_diagnostics(&transport)->uart_pe == 1U);

    mock.rx_result = TL_RS485_PORT_ERROR;
    tl_rs485_transport_rx_byte(&transport, 0x22U);
    tl_rs485_transport_poll(&transport, 4U);
    assert(tl_rs485_transport_diagnostics(&transport)->hal_rx_start_errors == 1U);
    tl_rs485_transport_uart_error(&transport, 0U);
    tl_rs485_transport_rx_recovery_complete(&transport, false);
    tl_rs485_transport_poll(&transport, 5U);
    assert(tl_rs485_transport_diagnostics(&transport)->recovery_failures >= 2U);
}

static void test_timeout_wrap_and_reinit(void) {
    TlRs485Transport transport; MockPort mock; uint8_t byte = 0x33U;
    start(&transport, &mock, UINT32_MAX - 2U);
    begin_tx(&transport, &mock, &byte, 1U, UINT32_MAX - 1U);
    assert(tl_rs485_transport_state(&transport) == TL_RS485_WAIT_TX_COMPLETE);
    tl_rs485_transport_poll(&transport, 3000U);
    assert(mock.abort_calls == 1U && tl_rs485_transport_diagnostics(&transport)->tx_timeouts == 1U);
    tl_rs485_transport_tx_aborted(&transport, 3001U);
    tl_rs485_transport_poll(&transport, 3001U);
    assert(!mock.direction_tx);
    start(&transport, &mock, 5U);
    assert(tl_rs485_transport_diagnostics(&transport)->tx_accepted == 0U && !mock.direction_tx);
}

static void test_baud_dependent_timeouts(void) {
    TlRs485Transport transport; MockPort mock; uint8_t maximum[TL_RS485_TX_MAX_BYTES];
    /* ceil(10,000,000 / baud): exact timing is deliberately not based on a
       115200-only per-byte approximation. */
    assert(tl_rs485_tx_wire_time_us(1U, 115200U) == 87U);
    assert(tl_rs485_tx_wire_time_us(256U, 115200U) == 22223U);
    assert(tl_rs485_tx_timeout_us(256U, 115200U) == 24223U);
    assert(tl_rs485_tx_wire_time_us(1U, 9600U) == 1042U);
    assert(tl_rs485_tx_wire_time_us(256U, 9600U) == 266667U);
    assert(tl_rs485_tx_timeout_us(256U, 9600U) == 268667U);
    assert(tl_rs485_tx_wire_time_us(1U, 0U) == UINT32_MAX);
    assert(tl_rs485_tx_timeout_us(1U, 0U) == UINT32_MAX);

    memset(maximum, 0x5AU, sizeof(maximum));
    memset(&mock, 0, sizeof(mock));
    mock.tx_result = mock.rx_result = mock.abort_result = TL_RS485_PORT_OK;
    {
        TlRs485Port mock_port = port(&mock);
        tl_rs485_transport_init(&transport, &mock_port, UINT32_MAX - 10U, 9600U);
    }
    tl_rs485_transport_poll(&transport, UINT32_MAX - 10U);
    assert(tl_rs485_transport_enqueue(&transport, maximum, sizeof(maximum)));
    tl_rs485_transport_poll(&transport, UINT32_MAX - 9U);
    tl_rs485_transport_poll(&transport, UINT32_MAX - 7U);
    assert(tl_rs485_transport_state(&transport) == TL_RS485_WAIT_TX_COMPLETE);
    /* Unsigned subtraction stays valid when TIM2 wraps before 268667 us. */
    tl_rs485_transport_poll(&transport, 268658U);
    assert(mock.abort_calls == 0U);
    tl_rs485_transport_poll(&transport, 268659U);
    assert(mock.abort_calls == 1U && tl_rs485_transport_diagnostics(&transport)->tx_timeouts == 1U);
}

static void test_four_diagnostic_frames(void) {
    TlRs485Transport transport; MockPort mock;
    const uint8_t one[] = { 0xD3U };
    const uint8_t short_frame[] = { 0x9AU, 0x00U, 0xFFU, 0x5CU, 0xE1U };
    uint8_t medium[32]; uint8_t maximum[TL_RS485_TX_MAX_BYTES];
    const uint8_t *frames[] = { one, short_frame, medium, maximum };
    const uint16_t lengths[] = { sizeof(one), sizeof(short_frame), sizeof(medium), sizeof(maximum) };
    uint32_t now = 100U;

    for (uint16_t i = 0U; i < sizeof(medium); ++i) medium[i] = (uint8_t)(0xA5U ^ (uint8_t)(i * 37U));
    for (uint16_t i = 0U; i < sizeof(maximum); ++i) maximum[i] = (uint8_t)(0x3CU ^ (uint8_t)(i * 73U));
    start(&transport, &mock, now);
    for (unsigned i = 0U; i < 4U; ++i)
        assert(tl_rs485_transport_enqueue(&transport, frames[i], lengths[i]));

    for (unsigned i = 0U; i < 4U; ++i) {
        tl_rs485_transport_poll(&transport, now++);
        assert(mock.direction_tx && tl_rs485_transport_state(&transport) == TL_RS485_PREPARE_TX);
        tl_rs485_transport_poll(&transport, now + TL_RS485_TX_ENABLE_SETTLE_US);
        now += TL_RS485_TX_ENABLE_SETTLE_US + 1U;
        assert(mock.tx_calls == i + 1U && mock.last_length == lengths[i] &&
               memcmp(mock.last_tx, frames[i], lengths[i]) == 0);
        tl_rs485_transport_tx_complete(&transport, now);
        tl_rs485_transport_poll(&transport, now++);
        if (i + 1U < 4U) {
            assert(mock.direction_tx && tl_rs485_transport_state(&transport) == TL_RS485_PREPARE_TX);
        } else {
            assert(!mock.direction_tx && tl_rs485_transport_state(&transport) == TL_RS485_IDLE_RX);
        }
    }
    assert(tl_rs485_transport_diagnostics(&transport)->tx_completed == 4U);
}

int main(void) {
    test_tx_and_queue();
    test_queue_and_tx_failures();
    test_rx_and_recovery();
    test_timeout_wrap_and_reinit();
    test_baud_dependent_timeouts();
    test_four_diagnostic_frames();
    return 0;
}
