#ifndef TL_NEXTION_STM32_H
#define TL_NEXTION_STM32_H

#include "ds18b20.h"
#include "channel_service.h"
#include "channel_model.h"
#include "nextion_diagnostics.h"
#include "rtc_adapter.h"
#include "galileosky_delivery.h"

#include <stdint.h>
#include <stdbool.h>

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
/* Called by USART1_IRQHandler only after it observed a PE/FE/NE/ORE flag.
 * The SR read is performed by the generated IRQ wrapper before HAL reads it. */
void tl_nextion_stm32_uart_irq_entry(uint32_t sr, uint32_t cr1, uint32_t cr3);
void tl_nextion_stm32_uart_irq_exit(void);
void tl_nextion_stm32_uart_error_context(uint32_t error_code,
                                         uint32_t rx_state, uint32_t g_state);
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
/* Only a special commissioning application registers this ingress. */
void tl_nextion_stm32_set_service_line_callback(TlNextionServiceLineCallback callback,
                                                void *context);
/* Sends ordinary Nextion property assignments, each FF-terminated by the
 * established transmitter.  It does not invent a second UART protocol. */
void tl_nextion_stm32_publish_utc_setup(const char *state, const char *info,
                                        const char *nonce, uint32_t remaining_seconds);
/* Read-only RTC presentation for the monitor and clock pages.  The calendar
 * and trust state are captured by the caller as one snapshot; this function
 * never touches the RTC, backup domain or UTC-setup authorization state. */
void tl_nextion_stm32_publish_utc_clock(const TlRtcCalendar *calendar,
                                        TlRtcTrustState trust_state,
                                        bool calendar_valid, uint32_t now_ms);
/* Publishes a read-only projection of the existing Galileosky ACK tracker.
 * No transport state, retry policy, or server protocol is changed here. */
void tl_nextion_stm32_publish_galileosky_status(
    const TlGalileoskyDeliveryLinkStatus *status, uint32_t now_ms);

#endif
