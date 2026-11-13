#ifndef TL_NEXTION_STM32_H
#define TL_NEXTION_STM32_H

#include "ds18b20.h"
#include "channel_service.h"
#include "channel_model.h"

#include <stdint.h>
#include <stdbool.h>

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
    uint32_t persistence_periodic_dropped;
    uint32_t persistence_snapshot_dropped;
    uint32_t persistence_ack_cancelled;
    uint32_t persistence_mandatory_blocked;
} TlNextionDiagnostics;

typedef enum {
    TL_NEXTION_PERSISTENCE_NORMAL = 0U,
    TL_NEXTION_PERSISTENCE_QUIESCING,
    TL_NEXTION_PERSISTENCE_QUIESCENT,
    TL_NEXTION_PERSISTENCE_RESUMING
} TlNextionPersistenceState;

typedef struct {
    uint8_t tx_count;
    bool tx_busy, waiting_ack, binding_reply_pending;
    bool snapshot_active, refresh_active, preparing_persistence;
    bool ack_quarantined;
    uint8_t persistence_state;
    uint32_t ack_wait_ms, tx_commands_after_prepare;
    uint32_t periodic_commands_dropped, snapshot_commands_dropped, periodic_acks_cancelled;
    uint32_t mandatory_messages_blocking;
    uint32_t tx_last_complete_ms, quiescent_ms;
} TlNextionPersistenceSnapshot;

extern volatile TlNextionDiagnostics tl_nextion_diagnostics;

void tl_nextion_stm32_init(TlDs18b20Service *service, TlChannelService *binding,
                           TlChannelModel *channels,
                           uint32_t now_ms);
void tl_nextion_stm32_poll(TlDs18b20Service *service, uint32_t now_ms);
void tl_nextion_stm32_rx_complete(void);
void tl_nextion_stm32_tx_complete(void);
void tl_nextion_stm32_uart_error(void);
/* True only when no Nextion TX command, ACK or snapshot is in flight. */
bool tl_nextion_stm32_can_persist(void);
/* Stop producing periodic traffic and drain/cancel existing work before Flash. */
void tl_nextion_stm32_prepare_persistence(void);
void tl_nextion_stm32_resume_after_persistence(uint32_t now_ms);
/* Emits the four-field application result after a deferred COMMIT has reached
 * a terminal state.  A pending COMMIT deliberately has no earlier success. */
bool tl_nextion_stm32_publish_binding_reply(const TlBindingReply *reply);
void tl_nextion_stm32_get_persistence_snapshot(TlNextionPersistenceSnapshot *snapshot,
                                               uint32_t now_ms);

#endif
