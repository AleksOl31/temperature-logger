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

static bool tl_nextion_time_reached(uint32_t now_ms, uint32_t deadline_ms) {
    return (int32_t)(now_ms - deadline_ms) >= 0;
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
            if (tl_nextion_snapshot_transfer_active(&snapshot_transfer)) {
                tl_nextion_snapshot_transfer_abort(&snapshot_transfer);
                ++tl_nextion_diagnostics.snapshot_aborted;
            }
            snapshot_start_pending = false;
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
           tl_nextion_queue_text(&protocol, command);
}

static bool tl_nextion_queue_number(const char *component, uint32_t value) {
    char command[TL_NEXTION_TX_COMMAND_CAPACITY];
    int length = snprintf(command, sizeof(command), "%s.val=%lu", component, (unsigned long)value);
    return length > 0 && (size_t)length < sizeof(command) &&
           tl_nextion_queue_text(&protocol, command);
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
    if (tl_nextion_queue_number(fields[binding_reply_step], value)) binding_reply_waiting_ack = true;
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
        !tl_nextion_queue_text(&protocol, command)) {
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
    tl_nextion_arm_rx();
}

void tl_nextion_stm32_poll(TlDs18b20Service *service, uint32_t now_ms) {
    tl_nextion_poll(&protocol);
    tl_nextion_diagnostics.rx_overflows = protocol.rx_overflows;
    tl_nextion_diagnostics.invalid_frames = protocol.protocol_errors;
    tl_nextion_arm_rx();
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
    if (!tl_nextion_snapshot_transfer_active(&snapshot_transfer) && !snapshot_start_pending &&
        (refresh_requested || tl_nextion_time_reached(now_ms, next_update_ms))) {
        if (!refresh_active) {
            refresh_active = true;
            refresh_requested = false;
            refresh_index = 0U;
            next_update_ms = now_ms + TL_NEXTION_UPDATE_PERIOD_MS;
        }
    }
    (void)current_page; /* mon.v* are global components, safe across page changes. */
    if (!tl_nextion_snapshot_transfer_active(&snapshot_transfer) && !snapshot_start_pending) {
        tl_nextion_pump_snapshot(service, now_ms);
    }
    /* A reply already accepted before a read request has priority; otherwise
       snapshot_start_pending could wait forever for it to drain. */
    if (!tl_nextion_snapshot_transfer_active(&snapshot_transfer)) {
        tl_nextion_pump_binding_reply();
    }
    tl_nextion_pump_channel_snapshot(service, now_ms);
    tl_nextion_start_tx(now_ms);
}

void tl_nextion_stm32_rx_complete(void) {
    rx_armed = false;
    tl_nextion_rx_isr(&protocol, rx_byte);
    tl_nextion_arm_rx();
}

void tl_nextion_stm32_tx_complete(void) {
    tx_busy = false;
}

void tl_nextion_stm32_uart_error(void) {
    rx_armed = false;
    tx_busy = false;
    ++tl_nextion_diagnostics.uart_errors;
    (void)HAL_UART_AbortReceive_IT(&huart1);
    tl_nextion_arm_rx();
}
