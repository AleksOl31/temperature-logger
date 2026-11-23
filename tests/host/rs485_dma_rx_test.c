#include "rs485_dma_rx.h"
#include "rs485_h2_test.h"
#include "rs485_transport.h"

#include <assert.h>
#include <stdint.h>
#include <string.h>

typedef struct {
    uint8_t bytes[1024];
    size_t used;
} Capture;

typedef struct { uint32_t rx_calls; bool direction_tx; } MockPort;

static void capture(void *context, uint8_t byte) {
    Capture *out = context;
    assert(out->used < sizeof(out->bytes));
    out->bytes[out->used++] = byte;
}
static void direction(void *context, bool tx) { ((MockPort *)context)->direction_tx = tx; }
static TlRs485PortStatus start_tx(void *context, const uint8_t *b, uint16_t n) {
    (void)context; (void)b; (void)n; return TL_RS485_PORT_OK;
}
static TlRs485PortStatus start_rx(void *context) {
    ++((MockPort *)context)->rx_calls; return TL_RS485_PORT_OK;
}
static TlRs485PortStatus abort_tx(void *context) { (void)context; return TL_RS485_PORT_OK; }
static void transport_sink(void *context, uint8_t byte) {
    tl_rs485_transport_rx_byte((TlRs485Transport *)context, byte);
}

static void make_request(uint16_t sequence, const uint8_t *payload, uint16_t payload_length,
                         uint8_t *frame, size_t *length) {
    uint16_t index = 0U;
    uint32_t crc;
    frame[index++] = TL_RS485_H2_MARKER0; frame[index++] = TL_RS485_H2_MARKER1;
    frame[index++] = TL_RS485_H2_VERSION; frame[index++] = TL_RS485_H2_REQUEST;
    frame[index++] = (uint8_t)sequence; frame[index++] = (uint8_t)(sequence >> 8U);
    frame[index++] = (uint8_t)payload_length; frame[index++] = (uint8_t)(payload_length >> 8U);
    memcpy(&frame[index], payload, payload_length); index = (uint16_t)(index + payload_length);
    crc = tl_rs485_h2_crc32(&frame[2], (uint16_t)(index - 2U));
    frame[index++] = (uint8_t)crc; frame[index++] = (uint8_t)(crc >> 8U);
    frame[index++] = (uint8_t)(crc >> 16U); frame[index++] = (uint8_t)(crc >> 24U);
    *length = index;
}

static void test_lengths_wrap_and_delayed_foreground(void) {
    TlRs485DmaRx dma;
    Capture out;
    uint8_t data[268];
    uint32_t overrun, discarded;
    for (uint16_t i = 0U; i < sizeof(data); ++i) data[i] = (uint8_t)(i ^ 0xA5U);
    tl_rs485_dma_rx_init(&dma); memset(&out, 0, sizeof(out));
    tl_rs485_dma_rx_simulate_write(&dma, data, 44U);
    assert(tl_rs485_dma_rx_drain(&dma, tl_rs485_dma_rx_simulated_total(&dma), true, capture, &out,
                                 &overrun, &discarded) == 44U);
    assert(overrun == 0U && discarded == 0U && memcmp(out.bytes, data, 44U) == 0);

    /* DMA continues during a simulated 960-us IRQ blackout (12 bytes at
       115200 8N1); the foreground does not touch it until afterwards. */
    tl_rs485_dma_rx_simulate_write(&dma, &data[44], 12U);
    assert(tl_rs485_dma_rx_drain(&dma, tl_rs485_dma_rx_simulated_total(&dma), true, capture, &out,
                                 &overrun, &discarded) == 12U);
    assert(memcmp(&out.bytes[44], &data[44], 12U) == 0);

    tl_rs485_dma_rx_simulate_write(&dma, &data[56], 212U);
    assert(tl_rs485_dma_rx_drain(&dma, tl_rs485_dma_rx_simulated_total(&dma), true, capture, &out,
                                 &overrun, &discarded) == 212U);
    assert(out.used == 268U && memcmp(out.bytes, data, sizeof(data)) == 0);

    /* A full request may cross the physical end of the DMA buffer. */
    tl_rs485_dma_rx_init(&dma); memset(&out, 0, sizeof(out));
    tl_rs485_dma_rx_simulate_write(&dma, data, 500U);
    (void)tl_rs485_dma_rx_drain(&dma, tl_rs485_dma_rx_simulated_total(&dma), false, capture, &out,
                                &overrun, &discarded);
    tl_rs485_dma_rx_simulate_write(&dma, data, sizeof(data));
    assert(tl_rs485_dma_rx_drain(&dma, tl_rs485_dma_rx_simulated_total(&dma), true, capture, &out,
                                 &overrun, &discarded) == sizeof(data));
    assert(overrun == 0U && memcmp(out.bytes, data, sizeof(data)) == 0);
}

static void test_overrun_and_own_tx_discard(void) {
    TlRs485DmaRx dma;
    Capture out;
    uint8_t data[600];
    uint32_t overrun, discarded;
    for (uint16_t i = 0U; i < sizeof(data); ++i) data[i] = (uint8_t)i;
    tl_rs485_dma_rx_init(&dma); memset(&out, 0, sizeof(out));
    tl_rs485_dma_rx_simulate_write(&dma, data, sizeof(data));
    assert(tl_rs485_dma_rx_drain(&dma, tl_rs485_dma_rx_simulated_total(&dma), true, capture, &out,
                                 &overrun, &discarded) == TL_RS485_DMA_RX_BUFFER_BYTES);
    assert(overrun == 88U && out.used == TL_RS485_DMA_RX_BUFFER_BYTES);
    assert(memcmp(out.bytes, &data[88], TL_RS485_DMA_RX_BUFFER_BYTES) == 0);

    tl_rs485_dma_rx_init(&dma); memset(&out, 0, sizeof(out));
    /* The pre-TX drain preserves a request that was already valid while RO
       was enabled. */
    tl_rs485_dma_rx_simulate_write(&dma, data, 16U);
    (void)tl_rs485_dma_rx_drain(&dma, tl_rs485_dma_rx_simulated_total(&dma), true, capture, &out,
                                &overrun, &discarded);
    assert(out.used == 16U && memcmp(out.bytes, data, 16U) == 0);

    /* During PB4=HIGH, producer keeps moving but no byte reaches the parser.
       The final discard is deliberately performed before PB4 becomes LOW. */
    tl_rs485_dma_rx_simulate_write(&dma, &data[16], 32U);
    assert(tl_rs485_dma_rx_drain(&dma, tl_rs485_dma_rx_simulated_total(&dma), false, capture, &out,
                                 &overrun, &discarded) == 32U);
    assert(discarded == 32U && out.used == 16U);

    /* First and following bytes sampled after PB4=LOW are delivered without
       waiting for a further main-loop epoch. */
    tl_rs485_dma_rx_simulate_write(&dma, &data[48], 32U);
    (void)tl_rs485_dma_rx_drain(&dma, tl_rs485_dma_rx_simulated_total(&dma), true, capture, &out,
                                &overrun, &discarded);
    assert(out.used == 48U && memcmp(&out.bytes[16], &data[48], 32U) == 0);

    /* The same post-LOW policy holds when producer crosses the DMA end. */
    tl_rs485_dma_rx_init(&dma); memset(&out, 0, sizeof(out));
    tl_rs485_dma_rx_simulate_write(&dma, data, 500U);
    (void)tl_rs485_dma_rx_drain(&dma, tl_rs485_dma_rx_simulated_total(&dma), false, capture, &out,
                                &overrun, &discarded);
    tl_rs485_dma_rx_simulate_write(&dma, data, 32U);
    (void)tl_rs485_dma_rx_drain(&dma, tl_rs485_dma_rx_simulated_total(&dma), true, capture, &out,
                                &overrun, &discarded);
    assert(out.used == 32U && memcmp(out.bytes, data, 32U) == 0);

    tl_rs485_dma_rx_init(&dma); memset(&out, 0, sizeof(out));
    tl_rs485_dma_rx_simulate_write(&dma, data, 32U);
    assert(tl_rs485_dma_rx_drain(&dma, tl_rs485_dma_rx_simulated_total(&dma), false, capture, &out,
                                 &overrun, &discarded) == 32U);
    assert(discarded == 32U && out.used == 0U);
    tl_rs485_dma_rx_simulate_write(&dma, &data[32], 32U);
    (void)tl_rs485_dma_rx_drain(&dma, tl_rs485_dma_rx_simulated_total(&dma), true, capture, &out,
                                &overrun, &discarded);
    assert(out.used == 32U && memcmp(out.bytes, &data[32], 32U) == 0);
}

static void test_h2_sequences_and_diagnostics(void) {
    TlRs485DmaRx dma;
    TlRs485Transport transport;
    TlRs485H2Test h2;
    MockPort mock = {0};
    TlRs485Port port = { &mock, direction, start_tx, start_rx, abort_tx };
    uint8_t payload[256];
    uint8_t frame[268];
    size_t length;
    uint32_t overrun, discarded;
    const uint16_t lengths[] = { 1U, 5U, 32U, 256U };
    tl_rs485_transport_init(&transport, &port, UINT32_MAX - 10U, TL_RS485_DEFAULT_BAUD);
    tl_rs485_transport_poll(&transport, UINT32_MAX - 10U);
    tl_rs485_h2_init(&h2, &transport);
    tl_rs485_dma_rx_init(&dma);
    for (uint16_t i = 0U; i < sizeof(payload); ++i) payload[i] = (uint8_t)(i + 3U);
    for (uint16_t i = 0U; i < sizeof(lengths) / sizeof(lengths[0]); ++i) {
        make_request((uint16_t)(i + 1U), payload, lengths[i], frame, &length);
        tl_rs485_dma_rx_simulate_write(&dma, frame, length);
        (void)tl_rs485_dma_rx_drain(&dma, tl_rs485_dma_rx_simulated_total(&dma), true, transport_sink,
                                    &transport, &overrun, &discarded);
        tl_rs485_h2_poll(&h2);
    }
    assert(tl_rs485_h2_diagnostics(&h2)->valid_requests == 4U);
    assert(tl_rs485_h2_diagnostics(&h2)->responses_queued == 4U);
    /* Host models retain the same public transport diagnostics used by the
       STM32 adapter for start/recovery/transfer-error observability. */
    tl_rs485_transport_dma_rx_start(&transport, TL_RS485_PORT_ERROR);
    tl_rs485_transport_dma_rx_transfer_error(&transport);
    tl_rs485_transport_dma_rx_recovery(&transport, false);
    /* UART recovery remains a foreground state transition: an ORE published
       from IRQ cannot spin or block the parser, and it accepts RX again after
       the adapter reports the DMA abort complete. */
    tl_rs485_transport_uart_error(&transport, 0x00000008U);
    tl_rs485_transport_poll(&transport, 5U);
    assert(tl_rs485_transport_state(&transport) == TL_RS485_ERROR_RECOVERY);
    tl_rs485_transport_rx_recovery_complete(&transport, true);
    tl_rs485_transport_poll(&transport, 6U);
    assert(tl_rs485_transport_state(&transport) != TL_RS485_ERROR_RECOVERY);
    assert(tl_rs485_transport_diagnostics(&transport)->dma_rx_start_failures == 1U);
    assert(tl_rs485_transport_diagnostics(&transport)->dma_rx_transfer_errors == 1U);
    assert(tl_rs485_transport_diagnostics(&transport)->dma_rx_recovery_failures == 1U);
    assert(tl_rs485_transport_diagnostics(&transport)->uart_ore == 1U);
}

int main(void) {
    test_lengths_wrap_and_delayed_foreground();
    test_overrun_and_own_tx_discard();
    test_h2_sequences_and_diagnostics();
    return 0;
}
