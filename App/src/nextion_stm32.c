#include "nextion_stm32.h"

#include "nextion_display.h"
#include "nextion_protocol.h"
#include "nextion_snapshot_transfer.h"
#include "microsecond_time.h"
#include "utc_arm_trace.h"
#include "usart.h"

#include <stdio.h>
#include <string.h>

enum { TL_NEXTION_UPDATE_PERIOD_MS = 1000U, TL_NEXTION_ACK_TIMEOUT_MS = 500U };
enum {
    TL_NEXTION_MON_PAGE_ID = 1U,
    TL_NEXTION_CLOCK_PAGE_ID = 4U,
    TL_NEXTION_CLOCK_UPDATE_PERIOD_MS = 1000U
};

volatile TlNextionDiagnostics tl_nextion_diagnostics;

static TlNextionProtocol protocol;
typedef struct {
    char state[16];
    char info[40];
    char nonce[16];
    uint32_t remaining_seconds;
    uint8_t step;
    bool pending;
} TlNextionUtcPresentation;
static TlNextionUtcPresentation utc_presentation;
typedef struct {
    char datetime[32];
    char trust[16];
    char status[40];
    uint16_t year;
    uint8_t month;
    uint8_t day;
    uint8_t hour;
    uint8_t minute;
    bool calendar_valid;
    uint32_t generation;
    uint8_t step;
    bool pending;
} TlNextionClockPresentation;
static TlNextionClockPresentation clock_presentation;
typedef struct {
    uint32_t acknowledgements;
    uint32_t generation;
    uint8_t state;
    uint8_t step;
    bool pending;
} TlNextionGalileoskyPresentation;
static TlNextionGalileoskyPresentation galileosky_presentation;
static uint8_t rx_byte;
static volatile bool rx_armed;
static volatile bool tx_busy;
static bool refresh_active;
static bool refresh_requested;
static uint8_t refresh_index;
static uint8_t accepted_count = 10U;
static uint8_t current_page;
static uint32_t next_update_ms;
static uint32_t next_clock_update_ms;
static uint32_t next_galileosky_update_ms;
static uint32_t tx_ack_deadline_ms;
static uint32_t tx_sequence;
static uint32_t current_tx_sequence;
static uint32_t current_tx_started_us;
static uint32_t current_tx_completed_us;
static uint32_t current_tx_ack_deadline_us;
static uint8_t current_tx_kind;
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
static uint32_t protocol_errors_observed;
static uint32_t uart_irq_active_sequence;
#if TL_ENABLE_UTC_SETUP_COMMISSIONING
static TlNextionServiceLineCallback service_line_callback;
static void *service_line_context;
static bool utc_trace_tx_inflight;

static bool tl_nextion_utc_presentation_command(const TlNextionTxCommand *command) {
    static const char *const setup_components[] = {
        "clock.utcstate", "clock.utcinfo", "clock.utcnonce", "clock.utcleft"
    };
    if (command == NULL) return false;
    for (uint8_t index = 0U;
         index < (uint8_t)(sizeof(setup_components) / sizeof(setup_components[0])); ++index) {
        size_t length = strlen(setup_components[index]);
        if (command->length >= length && memcmp(command->data, setup_components[index], length) == 0)
            return true;
    }
    return false;
}

static void tl_nextion_service_line_bridge(const char *line, void *context) {
    (void)context;
    if (line != NULL && strcmp(line, "UTC,ARM") == 0) {
        tl_utc_arm_trace_parser(HAL_GetTick());
    }
    if (service_line_callback != NULL) service_line_callback(line, service_line_context);
}
#endif

static bool tl_nextion_time_reached(uint32_t now_ms, uint32_t deadline_ms) {
    return (int32_t)(now_ms - deadline_ms) >= 0;
}

static bool tl_nextion_transport_paused(void) {
    return persistence_state != TL_NEXTION_PERSISTENCE_NORMAL;
}

static TlNextionAckCaptureInput tl_nextion_ack_capture_input(uint32_t timestamp_us,
                                                              uint8_t byte, uint8_t detail) {
    TlNextionAckCaptureInput input = {0};
    input.timestamp_us = timestamp_us;
    input.tx_sequence = current_tx_sequence;
    input.tx_started_us = current_tx_started_us;
    input.tx_completed_us = current_tx_completed_us;
    input.ack_deadline_us = current_tx_ack_deadline_us;
    input.uart_error_code = huart1.ErrorCode;
    input.parser_frame_length = protocol.frame_length;
    input.parser_ff_count = protocol.ff_count;
    input.tx_kind = current_tx_kind;
    input.tx_count = protocol.tx_count;
    input.byte = byte;
    input.detail = detail;
    if (protocol.tx_waiting_ack) input.flags |= TL_NEXTION_ACK_CAPTURE_TX_WAITING;
    if (tx_busy) input.flags |= TL_NEXTION_ACK_CAPTURE_TX_BUSY;
    if (rx_armed) input.flags |= TL_NEXTION_ACK_CAPTURE_RX_ARMED;
    return input;
}

static void tl_nextion_capture(TlNextionAckCaptureEventKind kind,
                               uint32_t timestamp_us, uint8_t byte, uint8_t detail) {
    TlNextionAckCaptureInput input = tl_nextion_ack_capture_input(timestamp_us, byte, detail);
    tl_nextion_ack_capture_record(&tl_nextion_diagnostics, kind, &input);
}

static void tl_nextion_abort_snapshot(TlNextionSnapshotAbortReason reason) {
    if (tl_nextion_snapshot_transfer_active(&snapshot_transfer) || snapshot_start_pending) {
        uint8_t state = (uint8_t)snapshot_transfer.state;
        uint16_t step = snapshot_transfer.step;
        tl_nextion_snapshot_transfer_abort(&snapshot_transfer);
        snapshot_start_pending = false;
        tl_nextion_diagnostics_snapshot_abort(&tl_nextion_diagnostics,
                                              reason, state, step, tl_microseconds_now());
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
    tl_nextion_abort_snapshot(TL_NEXTION_SNAPSHOT_ABORT_FLASH_PREPARE);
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
        tl_nextion_diagnostics_hal_rx_start_error(&tl_nextion_diagnostics,
                                                  (uint8_t)result, tl_microseconds_now());
        tl_nextion_capture(TL_NEXTION_ACK_CAPTURE_HAL_RX_RESTART_FAILURE,
                           tl_microseconds_now(), 0U, (uint8_t)result);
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
        tl_nextion_abort_snapshot(TL_NEXTION_SNAPSHOT_ABORT_NEW_REQUEST);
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
        tl_nextion_diagnostics_ack_received(&tl_nextion_diagnostics);
#if TL_ENABLE_UTC_SETUP_COMMISSIONING
        tl_utc_arm_trace_tx_ack(true, HAL_GetTick());
        utc_trace_tx_inflight = false;
#endif
        tl_nextion_capture(TL_NEXTION_ACK_CAPTURE_ACK_RECEIVED,
                           tl_microseconds_now(), 0x01U, 0U);
        return;
    }
    if (event->kind == TL_NEXTION_EVENT_ERROR) {
        ++tl_nextion_diagnostics.invalid_frames;
        return;
    }
    if (event->kind == TL_NEXTION_EVENT_COMMAND_ERROR) {
        bool matched = !tl_nextion_ack_quarantined(&protocol) &&
                       protocol.tx_waiting_ack && protocol.tx_count != 0U;
        uint8_t tx_class = current_tx_kind;
        tl_nextion_diagnostics_remote_command_error(&tl_nextion_diagnostics, matched,
                                                    event->value, tx_class,
                                                    tl_microseconds_now());
        if (!matched) return;
        tl_nextion_drop_current_tx(&protocol);
        if (tl_nextion_snapshot_transfer_active(&snapshot_transfer) &&
            snapshot_transfer.waiting_ack) {
            tl_nextion_abort_snapshot(TL_NEXTION_SNAPSHOT_ABORT_REMOTE_COMMAND_ERROR);
        } else if (binding_reply_pending && binding_reply_waiting_ack) {
            binding_reply_pending = false;
            binding_reply_waiting_ack = false;
        }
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
            tl_nextion_abort_snapshot(TL_NEXTION_SNAPSHOT_ABORT_INTERNAL);
        }
        if (event->kind == TL_NEXTION_EVENT_PAGE) {
            current_page = event->value;
        }
        refresh_requested = true;
        return;
    }
    if (event->kind == TL_NEXTION_EVENT_TEXT_DATA ||
        event->kind == TL_NEXTION_EVENT_NUMBER_DATA ||
        event->kind == TL_NEXTION_EVENT_SERIAL_BUFFER_OVERFLOW) {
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
        tl_nextion_abort_snapshot(TL_NEXTION_SNAPSHOT_ABORT_QUEUE_ERROR);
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

static void tl_nextion_pump_utc_presentation(void) {
    char command[TL_NEXTION_TX_COMMAND_CAPACITY];
    int length;
    const char *component;
    const char *text;
    if (!utc_presentation.pending || protocol.tx_count >= TL_NEXTION_TX_CAPACITY) return;
    if (utc_presentation.step == 0U) {
        component = "clock.utcstate";
        text = utc_presentation.state;
        length = snprintf(command, sizeof(command), "%s.txt=\"%s\"", component, text);
    } else if (utc_presentation.step == 1U) {
        component = "clock.utcinfo";
        text = utc_presentation.info;
        length = snprintf(command, sizeof(command), "%s.txt=\"%s\"", component, text);
    } else if (utc_presentation.step == 2U) {
        component = "clock.utcnonce";
        text = utc_presentation.nonce;
        length = snprintf(command, sizeof(command), "%s.txt=\"%s\"", component, text);
    } else {
        length = snprintf(command, sizeof(command), "clock.utcleft.val=%lu",
                          (unsigned long)utc_presentation.remaining_seconds);
    }
    if (length <= 0 || (size_t)length >= sizeof(command)) {
        utc_presentation.pending = false;
        return;
    }
    if (!tl_nextion_queue_text_class(&protocol, command, TL_NEXTION_TX_CLASS_OTHER)) return;
#if TL_ENABLE_UTC_SETUP_COMMISSIONING
    tl_utc_arm_trace_tx_queued(utc_presentation.step, (uint16_t)length, HAL_GetTick());
#endif
    ++utc_presentation.step;
    if (utc_presentation.step >= 4U) utc_presentation.pending = false;
}

static void tl_nextion_pump_clock_presentation(void) {
    char command[TL_NEXTION_TX_COMMAND_CAPACITY];
    const char *component;
    const char *text;
    int length;
    if (!clock_presentation.pending || protocol.tx_count >= TL_NEXTION_TX_CAPACITY) return;
    if (clock_presentation.step == 0U) {
        component = "clock.utcdatein";
        text = clock_presentation.datetime;
        length = snprintf(command, sizeof(command), "%s.txt=\"%s\"", component, text);
    } else if (clock_presentation.step == 1U) {
        component = "clock.utctrustin";
        text = clock_presentation.trust;
        length = snprintf(command, sizeof(command), "%s.txt=\"%s\"", component, text);
    } else if (clock_presentation.step == 2U) {
        component = "clock.utcstatusi";
        text = clock_presentation.status;
        length = snprintf(command, sizeof(command), "%s.txt=\"%s\"", component, text);
    }
#if TL_ENABLE_UTC_SETUP_COMMISSIONING
    else if (clock_presentation.step == 3U) {
        length = snprintf(command, sizeof(command), "clock.utcyearin.val=%u",
                          (unsigned)clock_presentation.year);
    } else if (clock_presentation.step == 4U) {
        length = snprintf(command, sizeof(command), "clock.utcmonthin.val=%u",
                          (unsigned)clock_presentation.month);
    } else if (clock_presentation.step == 5U) {
        length = snprintf(command, sizeof(command), "clock.utcdayin.val=%u",
                          (unsigned)clock_presentation.day);
    } else if (clock_presentation.step == 6U) {
        length = snprintf(command, sizeof(command), "clock.utchourin.val=%u",
                          (unsigned)clock_presentation.hour);
    } else if (clock_presentation.step == 7U) {
        length = snprintf(command, sizeof(command), "clock.utcminutein.val=%u",
                          (unsigned)clock_presentation.minute);
    } else if (clock_presentation.step == 8U) {
        length = snprintf(command, sizeof(command), "clock.utcvalidin.val=%u",
                          clock_presentation.calendar_valid ? 1U : 0U);
    } else {
        length = snprintf(command, sizeof(command), "clock.utcseq.val=%lu",
                          (unsigned long)clock_presentation.generation);
    }
#else
    else {
        length = snprintf(command, sizeof(command), "clock.utcseq.val=%lu",
                          (unsigned long)clock_presentation.generation);
    }
#endif
    if (length <= 0 || (size_t)length >= sizeof(command)) {
        clock_presentation.pending = false;
        return;
    }
    if (!tl_nextion_queue_text_class(&protocol, command, TL_NEXTION_TX_CLASS_PERIODIC)) return;
    ++clock_presentation.step;
    if (clock_presentation.step >=
#if TL_ENABLE_UTC_SETUP_COMMISSIONING
        10U
#else
        4U
#endif
    ) clock_presentation.pending = false;
}

static void tl_nextion_pump_galileosky_presentation(void) {
    char command[TL_NEXTION_TX_COMMAND_CAPACITY];
    int length;
    if (!galileosky_presentation.pending ||
        current_page != TL_NEXTION_MON_PAGE_ID ||
        protocol.tx_count >= TL_NEXTION_TX_CAPACITY) return;
    if (galileosky_presentation.step == 0U) {
        length = snprintf(command, sizeof(command), "mon.glinkin.val=%u",
                          (unsigned)galileosky_presentation.state);
    } else if (galileosky_presentation.step == 1U) {
        length = snprintf(command, sizeof(command), "mon.gackin.val=%lu",
                          (unsigned long)galileosky_presentation.acknowledgements);
    } else {
        length = snprintf(command, sizeof(command), "mon.glinkseq.val=%lu",
                          (unsigned long)galileosky_presentation.generation);
    }
    if (length <= 0 || (size_t)length >= sizeof(command)) {
        galileosky_presentation.pending = false;
        return;
    }
    if (!tl_nextion_queue_text_class(&protocol, command, TL_NEXTION_TX_CLASS_PERIODIC)) return;
    ++galileosky_presentation.step;
    if (galileosky_presentation.step >= 3U) galileosky_presentation.pending = false;
}

static void tl_nextion_start_tx(uint32_t now_ms) {
    const TlNextionTxCommand *command = tl_nextion_current_tx(&protocol);
    HAL_StatusTypeDef result;
    if (tx_busy || command == NULL) {
        return;
    }
    result = HAL_UART_Transmit_IT(&huart1, (uint8_t *)command->data, command->length);
    if (result == HAL_OK) {
        uint32_t timestamp_us = tl_microseconds_now();
        tx_busy = true;
        tl_nextion_mark_tx_started(&protocol);
        tx_ack_deadline_ms = now_ms + TL_NEXTION_ACK_TIMEOUT_MS;
        ++tx_sequence;
        if (tx_sequence == 0U) ++tx_sequence;
        current_tx_sequence = tx_sequence;
        current_tx_kind = command->kind;
        current_tx_started_us = timestamp_us;
        current_tx_completed_us = 0U;
        current_tx_ack_deadline_us = timestamp_us +
                                     (TL_NEXTION_ACK_TIMEOUT_MS * 1000U);
        ++tl_nextion_diagnostics.tx_commands;
        tl_nextion_capture(TL_NEXTION_ACK_CAPTURE_TX_STARTED, timestamp_us, 0U,
                           command->kind);
#if TL_ENABLE_UTC_SETUP_COMMISSIONING
        utc_trace_tx_inflight = tl_nextion_utc_presentation_command(command);
        if (utc_trace_tx_inflight) {
            tl_utc_arm_trace_tx_started(utc_presentation.step, command->length, now_ms);
        }
#endif
    } else if (result == HAL_BUSY) {
        ++tl_nextion_diagnostics.tx_retries;
    } else {
        ++tl_nextion_diagnostics.tx_errors;
        tl_nextion_diagnostics_hal_tx_start_error(&tl_nextion_diagnostics,
                                                  (uint8_t)result, tl_microseconds_now());
#if TL_ENABLE_UTC_SETUP_COMMISSIONING
        if (tl_nextion_utc_presentation_command(command)) {
            tl_utc_arm_trace_tx_start_error((uint8_t)result, now_ms);
        }
#endif
        tl_nextion_drop_current_tx(&protocol);
        if (tl_nextion_snapshot_transfer_active(&snapshot_transfer) &&
            snapshot_transfer.waiting_ack) {
            tl_nextion_abort_snapshot(TL_NEXTION_SNAPSHOT_ABORT_QUEUE_ERROR);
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
    tl_nextion_diagnostics_reset(&tl_nextion_diagnostics);
    tl_nextion_init(&protocol, tl_nextion_event, NULL);
    memset(&utc_presentation, 0, sizeof(utc_presentation));
    memset(&clock_presentation, 0, sizeof(clock_presentation));
    memset(&galileosky_presentation, 0, sizeof(galileosky_presentation));
    rx_armed = false;
    tx_busy = false;
    refresh_active = false;
    refresh_requested = true;
    refresh_index = 0U;
    accepted_count = 10U;
    current_page = 0U;
    next_update_ms = now_ms;
    next_clock_update_ms = now_ms;
    next_galileosky_update_ms = now_ms;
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
    protocol_errors_observed = 0U;
    uart_irq_active_sequence = 0U;
    tx_sequence = 0U;
    current_tx_sequence = 0U;
    current_tx_started_us = 0U;
    current_tx_completed_us = 0U;
    current_tx_ack_deadline_us = 0U;
    current_tx_kind = TL_NEXTION_TX_CLASS_OTHER;
#if TL_ENABLE_UTC_SETUP_COMMISSIONING
    utc_trace_tx_inflight = false;
#endif
    tl_nextion_diagnostics.ack_capture_state = TL_NEXTION_ACK_CAPTURE_ARMED;
    tl_nextion_arm_rx();
}

void tl_nextion_stm32_poll(TlDs18b20Service *service, uint32_t now_ms) {
    tl_nextion_poll(&protocol);
    tl_nextion_diagnostics.rx_overflows = protocol.rx_overflows;
    tl_nextion_diagnostics.invalid_frames = protocol.protocol_errors;
    if (protocol.protocol_errors != protocol_errors_observed) {
        tl_nextion_diagnostics_event(&tl_nextion_diagnostics,
                                     TL_NEXTION_DIAGNOSTIC_EVENT_INVALID_FRAME,
                                     tl_microseconds_now(), 0U, 0U);
        tl_nextion_capture(TL_NEXTION_ACK_CAPTURE_INVALID_FRAME,
                           tl_microseconds_now(), 0U, 0U);
        protocol_errors_observed = protocol.protocol_errors;
    }
    tl_nextion_arm_rx();
    tl_nextion_service_persistence(now_ms);
    if (protocol.tx_waiting_ack && !tx_busy && tl_nextion_time_reached(now_ms, tx_ack_deadline_ms)) {
        tl_nextion_capture(TL_NEXTION_ACK_CAPTURE_ACK_TIMEOUT,
                           tl_microseconds_now(), 0U, 0U);
        tl_nextion_drop_current_tx(&protocol);
        ++tl_nextion_diagnostics.tx_errors;
        tl_nextion_diagnostics_ack_timeout(&tl_nextion_diagnostics,
                                           tl_microseconds_now());
#if TL_ENABLE_UTC_SETUP_COMMISSIONING
        tl_utc_arm_trace_tx_ack(false, now_ms);
        utc_trace_tx_inflight = false;
#endif
        if (tl_nextion_snapshot_transfer_active(&snapshot_transfer) && snapshot_transfer.waiting_ack) {
            tl_nextion_abort_snapshot(TL_NEXTION_SNAPSHOT_ABORT_ACK_TIMEOUT);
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
    if (!tl_nextion_transport_paused()) tl_nextion_pump_utc_presentation();
    if (!tl_nextion_transport_paused()) tl_nextion_pump_clock_presentation();
    if (!tl_nextion_transport_paused()) tl_nextion_pump_galileosky_presentation();
    if (!tl_nextion_transport_paused() ||
        (persistence_state == TL_NEXTION_PERSISTENCE_QUIESCING && binding_reply_pending &&
         !tl_nextion_ack_quarantined(&protocol))) {
        tl_nextion_start_tx(now_ms);
    }
}

void tl_nextion_stm32_set_service_line_callback(TlNextionServiceLineCallback callback,
                                                void *context) {
#if TL_ENABLE_UTC_SETUP_COMMISSIONING
    service_line_callback = callback;
    service_line_context = context;
    tl_nextion_set_service_line_callback(&protocol, tl_nextion_service_line_bridge, NULL);
#else
    tl_nextion_set_service_line_callback(&protocol, callback, context);
#endif
}

void tl_nextion_stm32_publish_utc_setup(const char *state, const char *info,
                                        const char *nonce, uint32_t remaining_seconds) {
    (void)snprintf(utc_presentation.state, sizeof(utc_presentation.state), "%s",
                   state == NULL ? "UNTRUSTED" : state);
    (void)snprintf(utc_presentation.info, sizeof(utc_presentation.info), "%s",
                   info == NULL ? "" : info);
    (void)snprintf(utc_presentation.nonce, sizeof(utc_presentation.nonce), "%s",
                   nonce == NULL ? "" : nonce);
    utc_presentation.remaining_seconds = remaining_seconds;
    utc_presentation.step = 0U;
    utc_presentation.pending = true;
}

static const char *tl_nextion_clock_trust_name(TlRtcTrustState state) {
    switch (state) {
    case TL_RTC_TRUST_TRUSTED: return "TRUSTED";
    case TL_RTC_TRUST_VERIFYING: return "VERIFYING";
    case TL_RTC_TRUST_UNTRUSTED: return "UNTRUSTED";
    case TL_RTC_TRUST_FAULT: return "FAULT";
    default: return "UNINITIALIZED";
    }
}

static const char *tl_nextion_clock_status(TlRtcTrustState state, bool calendar_valid) {
    if (!calendar_valid) return "RTC calendar unavailable";
    switch (state) {
    case TL_RTC_TRUST_TRUSTED: return "UTC trusted";
    case TL_RTC_TRUST_VERIFYING: return "RTC verification in progress";
    case TL_RTC_TRUST_UNTRUSTED: return "UTC is not trusted";
    case TL_RTC_TRUST_FAULT: return "RTC fault";
    default: return "RTC is not initialized";
    }
}

void tl_nextion_stm32_publish_utc_clock(const TlRtcCalendar *calendar,
                                        TlRtcTrustState trust_state,
                                        bool calendar_valid, uint32_t now_ms) {
    if ((current_page != TL_NEXTION_MON_PAGE_ID && current_page != TL_NEXTION_CLOCK_PAGE_ID) ||
        clock_presentation.pending) return;
    if (!tl_nextion_time_reached(now_ms, next_clock_update_ms)) return;
    if (calendar_valid && calendar != NULL) {
        (void)snprintf(clock_presentation.datetime, sizeof(clock_presentation.datetime),
                       "%02u.%02u.%04u %02u:%02u:%02u UTC",
                       (unsigned)calendar->day, (unsigned)calendar->month,
                       (unsigned)calendar->year, (unsigned)calendar->hour,
                       (unsigned)calendar->minute, (unsigned)calendar->second);
    } else {
        (void)snprintf(clock_presentation.datetime, sizeof(clock_presentation.datetime),
                       "--.--.---- --:--:-- UTC");
    }
    (void)snprintf(clock_presentation.trust, sizeof(clock_presentation.trust), "%s",
                   tl_nextion_clock_trust_name(trust_state));
    (void)snprintf(clock_presentation.status, sizeof(clock_presentation.status), "%s",
                   tl_nextion_clock_status(trust_state, calendar_valid));
    clock_presentation.year = calendar_valid && calendar != NULL ? calendar->year : 0U;
    clock_presentation.month = calendar_valid && calendar != NULL ? calendar->month : 0U;
    clock_presentation.day = calendar_valid && calendar != NULL ? calendar->day : 0U;
    clock_presentation.hour = calendar_valid && calendar != NULL ? calendar->hour : 0U;
    clock_presentation.minute = calendar_valid && calendar != NULL ? calendar->minute : 0U;
    clock_presentation.calendar_valid = calendar_valid;
    ++clock_presentation.generation;
    if (clock_presentation.generation == 0U) ++clock_presentation.generation;
    clock_presentation.step = 0U;
    clock_presentation.pending = true;
    next_clock_update_ms = now_ms + TL_NEXTION_CLOCK_UPDATE_PERIOD_MS;
}

void tl_nextion_stm32_publish_galileosky_status(
    const TlGalileoskyDeliveryLinkStatus *status, uint32_t now_ms) {
    if (status == NULL || current_page != TL_NEXTION_MON_PAGE_ID ||
        galileosky_presentation.pending ||
        !tl_nextion_time_reached(now_ms, next_galileosky_update_ms)) return;
    galileosky_presentation.state = (uint8_t)status->state;
    galileosky_presentation.acknowledgements = status->ack_received;
    ++galileosky_presentation.generation;
    if (galileosky_presentation.generation == 0U) ++galileosky_presentation.generation;
    galileosky_presentation.step = 0U;
    galileosky_presentation.pending = true;
    next_galileosky_update_ms = now_ms + TL_NEXTION_UPDATE_PERIOD_MS;
}

void tl_nextion_stm32_rx_complete(void) {
    uint32_t timestamp_us = tl_microseconds_now();
    rx_armed = false;
    tl_nextion_capture(TL_NEXTION_ACK_CAPTURE_RX_BYTE, timestamp_us, rx_byte, 0U);
#if TL_ENABLE_UTC_SETUP_COMMISSIONING
    tl_utc_arm_trace_rx_byte(rx_byte, HAL_GetTick());
#endif
    tl_nextion_rx_isr(&protocol, rx_byte);
    tl_nextion_arm_rx();
}

void tl_nextion_stm32_tx_complete(void) {
    current_tx_completed_us = tl_microseconds_now();
    tx_busy = false;
#if TL_ENABLE_UTC_SETUP_COMMISSIONING
    if (utc_trace_tx_inflight) tl_utc_arm_trace_tx_completed(HAL_GetTick());
#endif
    tl_nextion_capture(TL_NEXTION_ACK_CAPTURE_TX_COMPLETED,
                       current_tx_completed_us, 0U, 0U);
    persistence_tx_last_complete_ms = HAL_GetTick();
}

void tl_nextion_stm32_uart_irq_entry(uint32_t sr, uint32_t cr1, uint32_t cr3) {
    uart_irq_active_sequence = tl_nextion_diagnostics_uart_irq_entry(
        &tl_nextion_diagnostics, sr, cr1, cr3, huart1.ErrorCode,
        (uint32_t)huart1.RxState, (uint32_t)huart1.gState, tl_microseconds_now());
}

void tl_nextion_stm32_uart_irq_exit(void) {
    uart_irq_active_sequence = 0U;
}

void tl_nextion_stm32_uart_error_context(uint32_t error_code,
                                          uint32_t rx_state, uint32_t g_state) {
    uint32_t mask = 0U;
    rx_armed = false;
    ++tl_nextion_diagnostics.uart_errors;
    if ((error_code & HAL_UART_ERROR_PE) != 0U) mask |= TL_NEXTION_UART_ERROR_PE;
    if ((error_code & HAL_UART_ERROR_FE) != 0U) mask |= TL_NEXTION_UART_ERROR_FE;
    if ((error_code & HAL_UART_ERROR_NE) != 0U) mask |= TL_NEXTION_UART_ERROR_NE;
    if ((error_code & HAL_UART_ERROR_ORE) != 0U) mask |= TL_NEXTION_UART_ERROR_ORE;
    tl_nextion_diagnostics_uart_error_callback(&tl_nextion_diagnostics,
                                               error_code, mask, rx_state, g_state,
                                               uart_irq_active_sequence,
                                               tl_microseconds_now());
    tl_nextion_capture(TL_NEXTION_ACK_CAPTURE_HAL_UART_ERROR,
                       tl_microseconds_now(), 0U, (uint8_t)mask);
    if ((error_code & HAL_UART_ERROR_ORE) != 0U) {
        /* On STM32F4 an ORE flag is cleared by reading SR followed by DR.
         * HAL has already ended interrupt RX for this blocking error.  Clear
         * the peripheral before enabling RXNEIE/EIE again, otherwise a stale
         * ORE may immediately re-pend USART1_IRQn. */
        __HAL_UART_CLEAR_OREFLAG(&huart1);
    } else {
        /* FE/NE/PE are non-blocking in the F4 HAL.  Preserve the previous
         * explicit receive restart behaviour for that separate error path. */
        (void)HAL_UART_AbortReceive_IT(&huart1);
    }
    /* A receive-side error does not prove that an in-flight TX reached TC.
     * HAL_UART_TxCpltCallback remains the sole owner of tx_busy. */
    tl_nextion_arm_rx();
}

void tl_nextion_stm32_uart_error(void) {
    tl_nextion_stm32_uart_error_context(huart1.ErrorCode, (uint32_t)huart1.RxState,
                                        (uint32_t)huart1.gState);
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
    tl_nextion_abort_snapshot(TL_NEXTION_SNAPSHOT_ABORT_FLASH_PREPARE);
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
