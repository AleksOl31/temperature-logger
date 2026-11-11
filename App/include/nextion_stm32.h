#ifndef TL_NEXTION_STM32_H
#define TL_NEXTION_STM32_H

#include "ds18b20.h"
#include "channel_service.h"
#include "channel_model.h"

#include <stdint.h>

typedef struct {
    uint32_t received_commands;
    uint32_t invalid_frames;
    uint32_t rx_overflows;
    uint32_t uart_errors;
    uint32_t tx_commands;
    uint32_t tx_errors;
    uint32_t tx_retries;
    uint32_t link_resets;
    uint32_t link_recoveries;
    uint32_t temperature_updates;
    uint32_t snapshot_requests;
    uint32_t snapshot_completed;
    uint32_t snapshot_aborted;
} TlNextionDiagnostics;

extern volatile TlNextionDiagnostics tl_nextion_diagnostics;

void tl_nextion_stm32_init(TlDs18b20Service *service, TlChannelService *binding,
                           TlChannelModel *channels,
                           uint32_t now_ms);
void tl_nextion_stm32_poll(TlDs18b20Service *service, uint32_t now_ms);
void tl_nextion_stm32_rx_complete(void);
void tl_nextion_stm32_tx_complete(void);
void tl_nextion_stm32_uart_error(void);

#endif
