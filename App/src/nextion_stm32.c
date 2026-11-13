#include "nextion_stm32.h"

#include "nextion_display.h"
#include "nextion_protocol.h"
#include "nextion_snapshot_transfer.h"
#include "usart.h"

#include <stdio.h>
#include <string.h>

enum { TL_NEXTION_UPDATE_PERIOD_MS = 1000U, TL_NEXTION_ACK_TIMEOUT_MS = 500U };

volatile TlNextionDiagnostics tl_nextion_diagnostics;

static TlNextionProtocol protocol;
static uint8_t rx_byte;
static volatile bool rx_armed;
static volatile bool tx_busy;
static bool refresh_active;
static bool refresh_requested;
static uint8_t refresh_index;
static uint8_t accepted_count = 10U;
static uint8_t current_page;
static uint32_t next_update_ms;
static uint32_t tx_ack_deadline_ms;
static TlChannelService *binding_service;
static TlChannelModel *channel_model;
static TlBindingReply binding_reply;
static uint8_t binding_reply_step;
static bool binding_reply_pending;
static bool binding_reply_waiting_ack;
static TlNextionSnapshotTransfer snapshot_transfer;
static bool snapshot_start_pending;
static uint16_t snapshot_request_id;
static uint32_t snapshot_generation;
static bool persistence_prepare;
static uint32_t persistence_tx_baseline;
static TlNextionPersistenceState persistence_state;
static uint32_t persistence_ack_quarantine_until_ms;
static uint32_t persistence_tx_last_complete_ms;
static uint32_t persistence_quiescent_ms;
static bool persistence_mandatory_reported;
static uint32_t persistence_periodic_dropped_baseline;
static uint32_t persistence_snapshot_dropped_baseline;
static uint32_t persistence_ack_cancelled_baseline;
static uint32_t persistence_mandatory_blocked_baseline;

static bool tl_nextion_time_reached(uint32_t now_ms, uint32_t deadline_ms) {
    return (int32_t)(now_ms - deadline_ms) >= 0;
}

static bool tl_nextion_transport_paused(void) {
    return persistence_state != TL_NEXTION_PERSISTENCE_NORMAL;
}

static void tl_nextion_abort_snapshot(void) {
    if (tl_nextion_snapshot_transfer_active(&snapshot_transfer) || snapshot_start_pending) {
        tl_nextion_snapshot_transfer_abort(&snapshot_transfer);
        snapshot_start_pending = false;
        ++tl_nextion_diagnostics.snapshot_aborted;
    }
}

static void tl_nextion_service_persistence(uint32_t now_ms) {
    uint8_t periodic_discarded;
    uint8_t snapshot_discarded;
    if (persistence_state != TL_NEXTION_PERSISTENCE_QUIESCING &&
        persistence_state != TL_NEXTION_PERSISTENCE_RESUMING) return;
    if (persistence_state == TL_NEXTION_PERSISTENCE_RESUMING) {
        if (tl_nextion_ack_quarantined(&protocol) &&
            !tl_nextion_time_reached(now_ms, persistence_ack_quarantine_until_ms)) return;
        tl_nextion_set_ack_quarantine(&protocol, false);
        persistence_state = TL_NEXTION_PERSISTENCE_NORMAL;
        refresh_requested = true;
        next_update_ms = now_ms;
        return;
    }
    if (tl_nextion_ack_quarantined(&protocol) &&
        tl_nextion_time_reached(now_ms, persistence_ack_quarantine_until_ms)) {
        tl_nextion_set_ack_quarantine(&protocol, false);
    }
    /* A configuration snapshot is disposable as a whole: without its final
       marker the HMI rejects it and retries. */
    tl_nextion_abort_snapshot();
    periodic_discarded = tl_nextion_discard_queued_tx(
        &protocol, TL_NEXTION_TX_CLASS_MASK(TL_NEXTION_TX_CLASS_PERIODIC));
    snapshot_discarded = tl_nextion_discard_queued_tx(
        &protocol, TL_NEXTION_TX_CLASS_MASK(TL_NEXTION_TX_CLASS_SNAPSHOT));
    tl_nextion_diagnostics.persistence_periodic_dropped += periodic_discarded;
    tl_nextion_diagnostics.persistence_snapshot_dropped += snapshot_discarded;
    /* HAL invokes TxCplt only after TC; before that an in-flight command must
       remain untouched.  Once TC has happened its ACK can be safely ignored
       and its queue slot retired. */
    if (!tx_busy && tl_nextion_cancel_waiting_tx(
            &protocol, TL_NEXTION_TX_CLASS_MASK(TL_NEXTION_TX_CLASS_PERIODIC) |
                       TL_NEXTION_TX_CLASS_MASK(TL_NEXTION_TX_CLASS_SNAPSHOT))) {
        ++tl_nextion_diagnostics.persistence_ack_cancelled;
        tl_nextion_set_ack_quarantine(&protocol, true);
        persistence_ack_quarantine_until_ms = now_ms + TL_NEXTION_ACK_TIMEOUT_MS;
    }
    if (binding_reply_pending) {
        if (!persistence_mandatory_reported) {
            ++tl_nextion_diagnostics.persistence_mandatory_blocked;
            persistence_mandatory_reported = true;
        }
        return;
    }
    if (!tx_busy && protocol.tx_count == 0U && !protocol.tx_waiting_ack &&
        !tl_nextion_ack_quarantined(&protocol)) {
        persistence_state = TL_NEXTION_PERSISTENCE_QUIESCENT;
        persistence_quiescent_ms = now_ms;
    }
}

static void tl_nextion_arm_rx(void) {
    HAL_StatusTypeDef result;
    if (rx_armed) {
        return;
    }
    result = HAL_UART_Receive_IT(&huart1, &rx_byte, 1U);
    if (result == HAL_OK) {
        rx_armed = true;
    } else if (result != HAL_BUSY) {
        ++tl_nextion_diagnostics.uart_errors;
    }
}

static bool tl_nextion_is_snapshot_request(const TlNextionEvent *event) {
    return event->kind == TL_NEXTION_EVENT_BINDING &&
           (event->binding_action == TL_NEXTION_BIND_GET_CONFIG ||
            event->binding_action == TL_NEXTION_BIND_GET_SENSORS) &&
           event->request_id != 0U;
}

static void tl_nextion_request_snapshot(uint16_t request_id) {
    if (tl_nextion_snapshot_transfer_active(&snapshot_transfer)) {
        /* A newly requested generation wins.  The current instruction is
           allowed to finish, but its completion marker is never emitted. */
        tl_nextion_snapshot_transfer_abort(&snapshot_transfer);
        ++tl_nextion_diagnostics.snapshot_aborted;
    }
    snapshot_request_id = request_id;
    snapshot_start_pending = true;
    ++tl_nextion_diagnostics.snapshot_requests;
}

static void tl_nextion_event(const TlNextionEvent *event, void *context) {
    (void)context;
    if (event->kind == TL_NEXTION_EVENT_ACK) {
        if (tl_nextion_ack_quarantined(&protocol)) return;
        if (tl_nextion_snapshot_transfer_active(&snapshot_transfer) &&
            snapshot_transfer.waiting_ack) {
            tl_nextion_snapshot_transfer_ack(&snapshot_transfer);
            if (snapshot_transfer.state == TL_NEXTION_SNAPSHOT_COMPLETE) {
                ++tl_nextion_diagnostics.snapshot_completed;
            }
        } else if (binding_reply_pending && binding_reply_waiting_ack) {
            binding_reply_waiting_ack = false;
            ++binding_reply_step;
            if (binding_reply_step == 4U) binding_reply_pending = false;
        }
        ++tl_nextion_diagnostics.link_recoveries;
        return;
    }
    if (event->kind == TL_NEXTION_EVENT_ERROR) {
        ++tl_nextion_diagnostics.invalid_frames;
        return;
    }
    if (tl_nextion_is_snapshot_request(event)) {
        tl_nextion_request_snapshot(event->request_id);
        return;
    }
    if (event->kind == TL_NEXTION_EVENT_BINDING && binding_service != NULL) {
        binding_reply = tl_channel_service_handle(binding_service, event);
        /* COMMIT has entered the application's persistence preparation.  It
           must not enqueue an early reply, otherwise that reply itself would
           keep USART1 non-quiescent. */
        if (binding_reply.code == TL_BIND_REPLY_PENDING) return;
        binding_reply_step = 0U;
        binding_reply_pending = true;
        return;
    }
    if (event->kind == TL_NEXTION_EVENT_QUERY || event->kind == TL_NEXTION_EVENT_READY ||
        event->kind == TL_NEXTION_EVENT_PAGE) {
        if (event->kind == TL_NEXTION_EVENT_READY) {
            ++tl_nextion_diagnostics.link_resets;
            tl_nextion_cancel_tx(&protocol);
            tx_busy = false;
            tl_nextion_abort_snapshot();
        }
        if (event->kind == TL_NEXTION_EVENT_PAGE) {
            current_page = event->value;
        }
        refresh_requested = true;
        return;
    }
    ++tl_nextion_diagnostics.received_commands;
    if (event->kind == TL_NEXTION_EVENT_COUNT) {
        accepted_count = event->value;
        refresh_requested = true;
    }
    /* Names, RTC and external output have no Stage 3A backend.  In particular,
       cfg.req/timeReq are deliberately not cleared: this avoids a false ACK. */
}

static bool tl_nextion_queue_value(const char *component, const char *value) {
    char command[TL_NEXTION_TX_COMMAND_CAPACITY];
    int length = snprintf(command, sizeof(command), "%s.txt=\"%s\"", component, value);
    return length > 0 && (size_t)length < sizeof(command) &&
           tl_nextion_queue_text_class(&protocol, command, TL_NEXTION_TX_CLASS_PERIODIC);
}

static bool tl_nextion_queue_number(const char *component, uint32_t value) {
    char command[TL_NEXTION_TX_COMMAND_CAPACITY];
    int length = snprintf(command, sizeof(command), "%s.val=%lu", component, (unsigned long)value);
    return length > 0 && (size_t)length < sizeof(command) &&
           tl_nextion_queue_text_class(&protocol, command, TL_NEXTION_TX_CLASS_PERIODIC);
}

static bool tl_nextion_queue_number_class(const char *component, uint32_t value,
                                          TlNextionTxClass kind) {
    char command[TL_NEXTION_TX_COMMAND_CAPACITY];
    int length = snprintf(command, sizeof(command), "%s.val=%lu", component, (unsigned long)value);
    return length > 0 && (size_t)length < sizeof(command) &&
           tl_nextion_queue_text_class(&protocol, command, kind);
}

static void tl_nextion_pump_binding_reply(void) {
    static const char *const fields[] = {"cfg.bind_id", "cfg.bind_result", "cfg.bind_error", "cfg.bind_ready"};
    uint32_t value;
    if (!binding_reply_pending || binding_reply_waiting_ack || protocol.tx_count != 0U || tx_busy) return;
    value = binding_reply_step == 0U ? binding_reply.request_id :
            binding_reply_step == 1U ?
                (binding_reply.code == TL_BIND_REPLY_DRAFT ? 1U :
                 binding_reply.code == TL_BIND_REPLY_COMMITTED ? 2U : 0U) :
            binding_reply_step == 2U ?
                (binding_reply.code == TL_BIND_REPLY_DRAFT ||
                 binding_reply.code == TL_BIND_REPLY_COMMITTED ||
                 binding_reply.code == TL_BIND_REPLY_OK ? 0U : binding_reply.code) :
            binding_reply.request_id;
    if (tl_nextion_queue_number_class(fields[binding_reply_step], value,
                                      TL_NEXTION_TX_CLASS_BINDING)) {
        binding_reply_waiting_ack = true;
    }
}

static void tl_nextion_pump_channel_snapshot(TlDs18b20Service *service, uint32_t now_ms) {
    char command[TL_NEXTION_SNAPSHOT_COMMAND_CAPACITY];
    if (snapshot_start_pending && protocol.tx_count == 0U && !tx_busy &&
        !protocol.tx_waiting_ack && !binding_reply_pending && channel_model != NULL) {
        ++snapshot_generation;
        if (snapshot_generation == 0U) ++snapshot_generation;
        {
            TlChannelSnapshot snapshot;
            tl_channel_snapshot_capture(&snapshot, channel_model, service, snapshot_generation, now_ms);
            tl_nextion_snapshot_transfer_start(&snapshot_transfer, &snapshot, snapshot_request_id);
        }
        snapshot_start_pending = false;
    }
    if (!tl_nextion_snapshot_transfer_active(&snapshot_transfer) ||
        snapshot_transfer.waiting_ack || protocol.tx_count != 0U || tx_busy) return;
    if (!tl_nextion_snapshot_transfer_next(&snapshot_transfer, command) ||
        !tl_nextion_queue_text_class(&protocol, command, TL_NEXTION_TX_CLASS_SNAPSHOT)) {
        tl_nextion_snapshot_transfer_abort(&snapshot_transfer);
        ++tl_nextion_diagnostics.snapshot_aborted;
    }
}

static void tl_nextion_pump_snapshot(TlDs18b20Service *service, uint32_t now_ms) {
    TlNextionDisplaySlot slots[TL_NEXTION_DISPLAY_SLOTS];
    char component[10];
    bool queued;

    if (!refresh_active) {
        return;
    }
    (void)service;
    (void)now_ms;
    tl_nextion_build_channel_slots(channel_model, slots);
    while (protocol.tx_count < TL_NEXTION_TX_CAPACITY && refresh_index < 13U) {
        if (refresh_index < TL_NEXTION_DISPLAY_SLOTS) {
            (void)snprintf(component, sizeof(component), "mon.v%u", (unsigned)(refresh_index + 1U));
            queued = tl_nextion_queue_value(component, slots[refresh_index].text);
        } else if (refresh_index == 10U) {
            queued = tl_nextion_queue_number("cfg.accept", accepted_count);
        } else if (refresh_index == 11U) {
            queued = tl_nextion_queue_number("cfg.out", 2U);
        } else {
            queued = tl_nextion_queue_number("cfg.age", 0U);
        }
        if (!queued) {
            break;
        }
        ++refresh_index;
    }
    if (refresh_index == 13U && protocol.tx_count == 0U && !tx_busy) {
        refresh_active = false;
        ++tl_nextion_diagnostics.temperature_updates;
    }
}

static void tl_nextion_start_tx(uint32_t now_ms) {
    const TlNextionTxCommand *command = tl_nextion_current_tx(&protocol);
    HAL_StatusTypeDef result;
    if (tx_busy || command == NULL) {
        return;
    }
    result = HAL_UART_Transmit_IT(&huart1, (uint8_t *)command->data, command->length);
    if (result == HAL_OK) {
        tx_busy = true;
        tl_nextion_mark_tx_started(&protocol);
        tx_ack_deadline_ms = now_ms + TL_NEXTION_ACK_TIMEOUT_MS;
        ++tl_nextion_diagnostics.tx_commands;
    } else if (result == HAL_BUSY) {
        ++tl_nextion_diagnostics.tx_retries;
    } else {
        ++tl_nextion_diagnostics.tx_errors;
        tl_nextion_drop_current_tx(&protocol);
        if (tl_nextion_snapshot_transfer_active(&snapshot_transfer) &&
            snapshot_transfer.waiting_ack) {
            tl_nextion_snapshot_transfer_abort(&snapshot_transfer);
            ++tl_nextion_diagnostics.snapshot_aborted;
        } else if (binding_reply_pending && binding_reply_waiting_ack) {
            binding_reply_pending = false;
            binding_reply_waiting_ack = false;
        }
    }
}

void tl_nextion_stm32_init(TlDs18b20Service *service, TlChannelService *binding,
                           TlChannelModel *channels,
                           uint32_t now_ms) {
    (void)service;
    memset((void *)&tl_nextion_diagnostics, 0, sizeof(tl_nextion_diagnostics));
    tl_nextion_init(&protocol, tl_nextion_event, NULL);
    rx_armed = false;
    tx_busy = false;
    refresh_active = false;
    refresh_requested = true;
    refresh_index = 0U;
    accepted_count = 10U;
    current_page = 0U;
    next_update_ms = now_ms;
    binding_service = binding;
    channel_model = channels;
    binding_reply_pending = false;
    binding_reply_waiting_ack = false;
    memset(&snapshot_transfer, 0, sizeof(snapshot_transfer));
    snapshot_start_pending = false;
    snapshot_generation = 0U;
    persistence_prepare = false;
    persistence_tx_baseline = 0U;
    persistence_state = TL_NEXTION_PERSISTENCE_NORMAL;
    persistence_ack_quarantine_until_ms = 0U;
    persistence_tx_last_complete_ms = now_ms;
    persistence_quiescent_ms = 0U;
    persistence_mandatory_reported = false;
    persistence_periodic_dropped_baseline = 0U;
    persistence_snapshot_dropped_baseline = 0U;
    persistence_ack_cancelled_baseline = 0U;
    persistence_mandatory_blocked_baseline = 0U;
    tl_nextion_arm_rx();
}

void tl_nextion_stm32_poll(TlDs18b20Service *service, uint32_t now_ms) {
    tl_nextion_poll(&protocol);
    tl_nextion_diagnostics.rx_overflows = protocol.rx_overflows;
    tl_nextion_diagnostics.invalid_frames = protocol.protocol_errors;
    tl_nextion_arm_rx();
    tl_nextion_service_persistence(now_ms);
    if (protocol.tx_waiting_ack && !tx_busy && tl_nextion_time_reached(now_ms, tx_ack_deadline_ms)) {
        tl_nextion_drop_current_tx(&protocol);
        ++tl_nextion_diagnostics.tx_errors;
        if (tl_nextion_snapshot_transfer_active(&snapshot_transfer) && snapshot_transfer.waiting_ack) {
            tl_nextion_snapshot_transfer_abort(&snapshot_transfer);
            ++tl_nextion_diagnostics.snapshot_aborted;
        } else if (binding_reply_pending && binding_reply_waiting_ack) {
            binding_reply_pending = false;
            binding_reply_waiting_ack = false;
        }
    }
    if (!tl_nextion_transport_paused() && !tl_nextion_snapshot_transfer_active(&snapshot_transfer) && !snapshot_start_pending &&
        (refresh_requested || tl_nextion_time_reached(now_ms, next_update_ms))) {
        if (!refresh_active) {
            refresh_active = true;
            refresh_requested = false;
            refresh_index = 0U;
            next_update_ms = now_ms + TL_NEXTION_UPDATE_PERIOD_MS;
        }
    }
    (void)current_page; /* mon.v* are global components, safe across page changes. */
    if (!tl_nextion_transport_paused() && !tl_nextion_snapshot_transfer_active(&snapshot_transfer) && !snapshot_start_pending) {
        tl_nextion_pump_snapshot(service, now_ms);
    }
    /* A reply already accepted before a read request has priority; otherwise
       snapshot_start_pending could wait forever for it to drain. */
    if ((!tl_nextion_transport_paused() ||
         (persistence_state == TL_NEXTION_PERSISTENCE_QUIESCING &&
          !tl_nextion_ack_quarantined(&protocol))) &&
        !tl_nextion_snapshot_transfer_active(&snapshot_transfer)) {
        tl_nextion_pump_binding_reply();
    }
    if (!tl_nextion_transport_paused()) tl_nextion_pump_channel_snapshot(service, now_ms);
    if (!tl_nextion_transport_paused() ||
        (persistence_state == TL_NEXTION_PERSISTENCE_QUIESCING && binding_reply_pending &&
         !tl_nextion_ack_quarantined(&protocol))) {
        tl_nextion_start_tx(now_ms);
    }
}

void tl_nextion_stm32_rx_complete(void) {
    rx_armed = false;
    tl_nextion_rx_isr(&protocol, rx_byte);
    tl_nextion_arm_rx();
}

void tl_nextion_stm32_tx_complete(void) {
    tx_busy = false;
    persistence_tx_last_complete_ms = HAL_GetTick();
}

void tl_nextion_stm32_uart_error(void) {
    rx_armed = false;
    tx_busy = false;
    ++tl_nextion_diagnostics.uart_errors;
    (void)HAL_UART_AbortReceive_IT(&huart1);
    tl_nextion_arm_rx();
}

bool tl_nextion_stm32_can_persist(void) {
    return persistence_state == TL_NEXTION_PERSISTENCE_QUIESCENT && !tx_busy &&
           protocol.tx_count == 0U && !protocol.tx_waiting_ack && !binding_reply_pending &&
           !snapshot_start_pending && !refresh_active &&
           !tl_nextion_snapshot_transfer_active(&snapshot_transfer);
}

void tl_nextion_stm32_prepare_persistence(void) {
    if (persistence_prepare) return;
    persistence_tx_baseline = tl_nextion_diagnostics.tx_commands;
    persistence_periodic_dropped_baseline = tl_nextion_diagnostics.persistence_periodic_dropped;
    persistence_snapshot_dropped_baseline = tl_nextion_diagnostics.persistence_snapshot_dropped;
    persistence_ack_cancelled_baseline = tl_nextion_diagnostics.persistence_ack_cancelled;
    persistence_mandatory_blocked_baseline = tl_nextion_diagnostics.persistence_mandatory_blocked;
    persistence_prepare = true;
    persistence_state = TL_NEXTION_PERSISTENCE_QUIESCING;
    persistence_mandatory_reported = false;
    /* Periodic data are disposable; an incomplete requested snapshot is
       deliberately aborted so the HMI retries instead of receiving a lie. */
    refresh_active = false;
    refresh_requested = false;
    tl_nextion_abort_snapshot();
}

void tl_nextion_stm32_resume_after_persistence(uint32_t now_ms) {
    persistence_prepare = false;
    if (tl_nextion_ack_quarantined(&protocol) &&
        !tl_nextion_time_reached(now_ms, persistence_ack_quarantine_until_ms)) {
        persistence_state = TL_NEXTION_PERSISTENCE_RESUMING;
    } else {
        tl_nextion_set_ack_quarantine(&protocol, false);
        persistence_state = TL_NEXTION_PERSISTENCE_NORMAL;
        refresh_requested = true;
        next_update_ms = now_ms;
    }
}

bool tl_nextion_stm32_publish_binding_reply(const TlBindingReply *reply) {
    if (reply == NULL || binding_reply_pending) return false;
    binding_reply = *reply;
    binding_reply_step = 0U;
    binding_reply_waiting_ack = false;
    binding_reply_pending = true;
    return true;
}

void tl_nextion_stm32_get_persistence_snapshot(TlNextionPersistenceSnapshot *snapshot,
                                               uint32_t now_ms) {
    if (snapshot == NULL) return;
    snapshot->tx_count = protocol.tx_count;
    snapshot->tx_busy = tx_busy;
    snapshot->waiting_ack = protocol.tx_waiting_ack;
    snapshot->binding_reply_pending = binding_reply_pending;
    snapshot->snapshot_active = snapshot_start_pending ||
                                tl_nextion_snapshot_transfer_active(&snapshot_transfer);
    snapshot->refresh_active = refresh_active;
    snapshot->preparing_persistence = persistence_prepare;
    snapshot->ack_quarantined = tl_nextion_ack_quarantined(&protocol);
    snapshot->persistence_state = (uint8_t)persistence_state;
    snapshot->ack_wait_ms = protocol.tx_waiting_ack ?
        (uint32_t)(now_ms - (tx_ack_deadline_ms - TL_NEXTION_ACK_TIMEOUT_MS)) : 0U;
    snapshot->tx_commands_after_prepare = tl_nextion_diagnostics.tx_commands -
                                          persistence_tx_baseline;
    snapshot->periodic_commands_dropped = tl_nextion_diagnostics.persistence_periodic_dropped -
                                          persistence_periodic_dropped_baseline;
    snapshot->snapshot_commands_dropped = tl_nextion_diagnostics.persistence_snapshot_dropped -
                                          persistence_snapshot_dropped_baseline;
    snapshot->periodic_acks_cancelled = tl_nextion_diagnostics.persistence_ack_cancelled -
                                        persistence_ack_cancelled_baseline;
    snapshot->mandatory_messages_blocking = tl_nextion_diagnostics.persistence_mandatory_blocked -
                                            persistence_mandatory_blocked_baseline;
    snapshot->tx_last_complete_ms = persistence_tx_last_complete_ms;
    snapshot->quiescent_ms = persistence_quiescent_ms;
}
