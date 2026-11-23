#ifndef TL_RS485_DMA_RX_H
#define TL_RS485_DMA_RX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* 512 bytes are 44.4 ms of 8N1 traffic at 115200 bit/s.  The largest H2
 * request is 268 bytes, so this retains a full request while the foreground
 * is temporarily occupied by the 1-Wire service. */
enum { TL_RS485_DMA_RX_BUFFER_BYTES = 512U };

typedef void (*TlRs485DmaRxSink)(void *context, uint8_t byte);

typedef struct {
    uint8_t bytes[TL_RS485_DMA_RX_BUFFER_BYTES];
    volatile uint32_t completed_cycles;
    uint32_t consumed_total;
    uint32_t overruns;
    uint32_t discarded;
    uint16_t simulated_write_position;
} TlRs485DmaRx;

void tl_rs485_dma_rx_init(TlRs485DmaRx *rx);
/* Call only from the circular-DMA transfer-complete callback. */
void tl_rs485_dma_rx_complete_cycle(TlRs485DmaRx *rx);
/* Drops bytes already written by DMA.  It is used on the RX->TX boundary so
 * data sampled while MAX3485 RO is disabled cannot reach the protocol parser. */
void tl_rs485_dma_rx_resynchronise(TlRs485DmaRx *rx, uint32_t producer_total);
/* Moves all available bytes to sink.  producer_total is sampled by the DMA
 * adapter with its cycle counter bracketing the NDTR read, so it never mixes
 * a pre-wrap NDTR with a post-wrap completion count. */
size_t tl_rs485_dma_rx_drain(TlRs485DmaRx *rx, uint32_t producer_total,
                             bool deliver, TlRs485DmaRxSink sink, void *context,
                             uint32_t *overrun_bytes, uint32_t *discarded_bytes);
uint32_t tl_rs485_dma_rx_simulated_total(const TlRs485DmaRx *rx);

/* Host-only producer helper.  It deliberately models DMA writes independent
 * of CPU IRQ service; production code never calls it. */
void tl_rs485_dma_rx_simulate_write(TlRs485DmaRx *rx, const uint8_t *bytes, size_t length);

#endif
