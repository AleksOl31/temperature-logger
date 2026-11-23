#include "rs485_dma_rx.h"

#include <string.h>

void tl_rs485_dma_rx_init(TlRs485DmaRx *rx) {
    if (rx == NULL) return;
    memset(rx, 0, sizeof(*rx));
}

void tl_rs485_dma_rx_complete_cycle(TlRs485DmaRx *rx) {
    if (rx != NULL) ++rx->completed_cycles;
}

void tl_rs485_dma_rx_resynchronise(TlRs485DmaRx *rx, uint32_t producer_total) {
    if (rx == NULL) return;
    rx->consumed_total = producer_total;
}

size_t tl_rs485_dma_rx_drain(TlRs485DmaRx *rx, uint32_t produced,
                             bool deliver, TlRs485DmaRxSink sink, void *context,
                             uint32_t *overrun_bytes, uint32_t *discarded_bytes) {
    uint32_t available;
    size_t moved = 0U;
    if (overrun_bytes != NULL) *overrun_bytes = 0U;
    if (discarded_bytes != NULL) *discarded_bytes = 0U;
    if (rx == NULL) return 0U;

    /* The adapter guarantees a monotonic, same-epoch snapshot. */
    if (produced < rx->consumed_total) return 0U;
    available = produced - rx->consumed_total;
    if (available > TL_RS485_DMA_RX_BUFFER_BYTES) {
        uint32_t lost = available - TL_RS485_DMA_RX_BUFFER_BYTES;
        rx->consumed_total += lost;
        rx->overruns += lost;
        if (overrun_bytes != NULL) *overrun_bytes = lost;
        available = TL_RS485_DMA_RX_BUFFER_BYTES;
    }
    while (available-- != 0U) {
        uint8_t byte = rx->bytes[rx->consumed_total % TL_RS485_DMA_RX_BUFFER_BYTES];
        ++rx->consumed_total;
        ++moved;
        if (deliver && sink != NULL) sink(context, byte);
        else {
            ++rx->discarded;
            if (discarded_bytes != NULL) ++*discarded_bytes;
        }
    }
    return moved;
}

uint32_t tl_rs485_dma_rx_simulated_total(const TlRs485DmaRx *rx) {
    if (rx == NULL) return 0U;
    return rx->completed_cycles * TL_RS485_DMA_RX_BUFFER_BYTES + rx->simulated_write_position;
}

void tl_rs485_dma_rx_simulate_write(TlRs485DmaRx *rx, const uint8_t *bytes, size_t length) {
    size_t index;
    if (rx == NULL || bytes == NULL) return;
    for (index = 0U; index < length; ++index) {
        rx->bytes[rx->simulated_write_position++] = bytes[index];
        if (rx->simulated_write_position == TL_RS485_DMA_RX_BUFFER_BYTES) {
            rx->simulated_write_position = 0U;
            ++rx->completed_cycles;
        }
    }
}
