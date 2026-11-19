#include "nextion_diagnostics.h"

#include <string.h>

void tl_nextion_diagnostics_reset(volatile TlNextionDiagnostics *d) {
    if (d != NULL) memset((void *)d, 0, sizeof(*d));
}

void tl_nextion_diagnostics_event(volatile TlNextionDiagnostics *d,
                                  TlNextionDiagnosticEventKind kind,
                                  uint32_t timestamp_us, uint8_t detail,
                                  uint16_t step) {
    volatile TlNextionDiagnosticEvent *event;
    uint32_t sequence;
    if (d == NULL) return;
    /*
     * The writer can be entered from main code and a UART IRQ.  Do not spin
     * in the IRQ: preserving the transport is more important than retaining
     * one diagnostic entry.  Byte accesses are atomic on Cortex-M.
     */
    if (d->event_writing != 0U) {
        ++d->event_dropped;
        return;
    }
    d->event_writing = 1U;
    event = &d->events[d->event_head];
    sequence = d->event_sequence + 2U;
    if (sequence == 0U) sequence = 2U;
    event->sequence = sequence - 1U;
    event->timestamp_us = timestamp_us;
    event->kind = (uint8_t)kind;
    event->detail = detail;
    event->step = step;
    event->sequence = sequence;
    d->event_sequence = sequence;
    d->event_head = (uint8_t)((d->event_head + 1U) % TL_NEXTION_DIAGNOSTIC_EVENT_CAPACITY);
    if (d->event_count < TL_NEXTION_DIAGNOSTIC_EVENT_CAPACITY) ++d->event_count;
    d->event_writing = 0U;
}

void tl_nextion_diagnostics_ack_received(volatile TlNextionDiagnostics *d) {
    if (d != NULL) ++d->ack_received;
}

void tl_nextion_diagnostics_ack_timeout(volatile TlNextionDiagnostics *d, uint32_t timestamp_us) {
    if (d == NULL) return;
    ++d->ack_timeouts;
    tl_nextion_diagnostics_event(d, TL_NEXTION_DIAGNOSTIC_EVENT_ACK_TIMEOUT,
                                 timestamp_us, 0U, 0U);
}

void tl_nextion_diagnostics_hal_tx_start_error(volatile TlNextionDiagnostics *d,
                                               uint8_t status, uint32_t timestamp_us) {
    if (d == NULL) return;
    ++d->hal_tx_start_errors;
    tl_nextion_diagnostics_event(d, TL_NEXTION_DIAGNOSTIC_EVENT_HAL_TX_START_ERROR,
                                 timestamp_us, status, 0U);
}

void tl_nextion_diagnostics_hal_rx_start_error(volatile TlNextionDiagnostics *d,
                                               uint8_t status, uint32_t timestamp_us) {
    if (d == NULL) return;
    ++d->hal_rx_start_errors;
    tl_nextion_diagnostics_event(d, TL_NEXTION_DIAGNOSTIC_EVENT_HAL_RX_START_ERROR,
                                 timestamp_us, status, 0U);
}

static uint32_t tl_nextion_uart_context_write(volatile TlNextionDiagnostics *d,
                                              TlNextionUartContextKind kind,
                                              uint32_t irq_sequence,
                                              uint32_t sr, uint32_t cr1, uint32_t cr3,
                                              uint32_t error_code, uint32_t rx_state,
                                              uint32_t g_state, uint8_t linked,
                                              uint32_t timestamp_us) {
    volatile TlNextionUartErrorContext *context;
    uint32_t sequence;
    if (d == NULL) return 0U;
    if (d->uart_context_writing != 0U) {
        ++d->uart_context_dropped;
        return 0U;
    }
    d->uart_context_writing = 1U;
    context = &d->uart_contexts[d->uart_context_head];
    sequence = d->uart_context_sequence + 2U;
    if (sequence == 0U) sequence = 2U;
    context->sequence = sequence - 1U;
    context->timestamp_us = timestamp_us;
    context->irq_sequence = irq_sequence;
    context->sr = sr;
    context->cr1 = cr1;
    context->cr3 = cr3;
    context->error_code = error_code;
    context->rx_state = rx_state;
    context->g_state = g_state;
    context->kind = (uint8_t)kind;
    context->callback_linked = linked;
    context->sequence = sequence;
    d->uart_context_sequence = sequence;
    d->uart_context_head = (uint8_t)((d->uart_context_head + 1U) %
                                     TL_NEXTION_UART_ERROR_CONTEXT_CAPACITY);
    if (d->uart_context_count < TL_NEXTION_UART_ERROR_CONTEXT_CAPACITY) {
        ++d->uart_context_count;
    } else {
        ++d->uart_context_overwritten;
    }
    d->uart_context_writing = 0U;
    return sequence;
}

static bool tl_nextion_uart_context_find_irq(const volatile TlNextionDiagnostics *d,
                                             uint32_t sequence,
                                             uint32_t *sr, uint32_t *cr1,
                                             uint32_t *cr3) {
    uint8_t index;
    if (d == NULL || sequence == 0U) return false;
    for (index = 0U; index < TL_NEXTION_UART_ERROR_CONTEXT_CAPACITY; ++index) {
        const volatile TlNextionUartErrorContext *context = &d->uart_contexts[index];
        uint32_t before = context->sequence;
        if (before != sequence || (before & 1U) != 0U) continue;
        if (context->kind != TL_NEXTION_UART_CONTEXT_IRQ_ENTRY ||
            context->sequence != before) continue;
        *sr = context->sr;
        *cr1 = context->cr1;
        *cr3 = context->cr3;
        return context->sequence == before;
    }
    return false;
}

uint32_t tl_nextion_diagnostics_uart_irq_entry(volatile TlNextionDiagnostics *d,
                                               uint32_t sr, uint32_t cr1, uint32_t cr3,
                                               uint32_t error_code, uint32_t rx_state,
                                               uint32_t g_state, uint32_t timestamp_us) {
    uint32_t sequence;
    if (d == NULL) return 0U;
    ++d->uart_error_irq_entries;
    sequence = tl_nextion_uart_context_write(d, TL_NEXTION_UART_CONTEXT_IRQ_ENTRY,
                                             0U, sr, cr1, cr3, error_code, rx_state,
                                             g_state, 0U, timestamp_us);
    tl_nextion_diagnostics_event(d, TL_NEXTION_DIAGNOSTIC_EVENT_UART_IRQ_ERROR,
                                 timestamp_us, 0U, 0U);
    return sequence;
}

void tl_nextion_diagnostics_uart_error_callback(volatile TlNextionDiagnostics *d,
                                                uint32_t error_code, uint32_t error_mask,
                                                uint32_t rx_state,
                                                uint32_t g_state, uint32_t irq_sequence,
                                                uint32_t timestamp_us) {
    uint32_t sr = 0U, cr1 = 0U, cr3 = 0U;
    bool linked;
    if (d == NULL) return;
    linked = tl_nextion_uart_context_find_irq(d, irq_sequence, &sr, &cr1, &cr3);
    ++d->hal_uart_error_callbacks;
    if (error_code == 0U) ++d->uart_error_callback_zero_code;
    if (!linked) ++d->uart_error_callback_unlinked;
    if ((error_mask & TL_NEXTION_UART_ERROR_PE) != 0U) ++d->uart_pe_errors;
    if ((error_mask & TL_NEXTION_UART_ERROR_FE) != 0U) ++d->uart_fe_errors;
    if ((error_mask & TL_NEXTION_UART_ERROR_NE) != 0U) ++d->uart_ne_errors;
    if ((error_mask & TL_NEXTION_UART_ERROR_ORE) != 0U) ++d->uart_ore_errors;
    (void)tl_nextion_uart_context_write(d, TL_NEXTION_UART_CONTEXT_HAL_ERROR_CALLBACK,
                                        irq_sequence, sr, cr1, cr3, error_code, rx_state,
                                        g_state, linked ? 1U : 0U, timestamp_us);
    tl_nextion_diagnostics_event(d, TL_NEXTION_DIAGNOSTIC_EVENT_HAL_UART_ERROR,
                                 timestamp_us, (uint8_t)error_mask,
                                 linked ? (uint16_t)irq_sequence : UINT16_MAX);
}

void tl_nextion_diagnostics_uart_error(volatile TlNextionDiagnostics *d,
                                       uint32_t mask, uint32_t timestamp_us) {
    tl_nextion_diagnostics_uart_error_callback(d, mask, mask, 0U, 0U, 0U, timestamp_us);
}

void tl_nextion_diagnostics_remote_command_error(volatile TlNextionDiagnostics *d,
                                                 bool matched, uint8_t code,
                                                 uint8_t tx_class,
                                                 uint32_t timestamp_us) {
    if (d == NULL) return;
    if (matched) {
        ++d->remote_command_errors;
        d->last_remote_command_error = code;
        d->last_remote_command_error_class = tx_class;
    } else {
        ++d->remote_command_error_orphans;
    }
    tl_nextion_diagnostics_event(d, TL_NEXTION_DIAGNOSTIC_EVENT_REMOTE_COMMAND_ERROR,
                                 timestamp_us, code, matched ? tx_class : UINT16_MAX);
}

void tl_nextion_diagnostics_snapshot_abort(volatile TlNextionDiagnostics *d,
                                           TlNextionSnapshotAbortReason reason,
                                           uint8_t state, uint16_t step,
                                           uint32_t timestamp_us) {
    if (d == NULL) return;
    ++d->snapshot_aborted;
    d->last_snapshot_abort_reason = (uint8_t)reason;
    d->last_snapshot_abort_state = state;
    d->last_snapshot_abort_step = step;
    if (reason == TL_NEXTION_SNAPSHOT_ABORT_NEW_REQUEST) ++d->snapshot_abort_new_request;
    else if (reason == TL_NEXTION_SNAPSHOT_ABORT_ACK_TIMEOUT) ++d->snapshot_abort_ack_timeout;
    else if (reason == TL_NEXTION_SNAPSHOT_ABORT_REMOTE_COMMAND_ERROR)
        ++d->snapshot_abort_remote_command_error;
    else if (reason == TL_NEXTION_SNAPSHOT_ABORT_QUEUE_ERROR) ++d->snapshot_abort_queue_error;
    else if (reason == TL_NEXTION_SNAPSHOT_ABORT_FLASH_PREPARE) ++d->snapshot_abort_flash_prepare;
    else ++d->snapshot_abort_internal;
    tl_nextion_diagnostics_event(d, TL_NEXTION_DIAGNOSTIC_EVENT_SNAPSHOT_ABORT,
                                 timestamp_us, (uint8_t)reason, step);
}

bool tl_nextion_diagnostics_event_copy(const volatile TlNextionDiagnostics *d,
                                       uint8_t index, TlNextionDiagnosticEvent *out) {
    const volatile TlNextionDiagnosticEvent *event;
    uint32_t before, after;
    if (d == NULL || out == NULL || index >= TL_NEXTION_DIAGNOSTIC_EVENT_CAPACITY) return false;
    event = &d->events[index];
    before = event->sequence;
    if ((before & 1U) != 0U || before == 0U) return false;
    out->timestamp_us = event->timestamp_us;
    out->kind = event->kind;
    out->detail = event->detail;
    out->step = event->step;
    after = event->sequence;
    if (before != after || (after & 1U) != 0U) return false;
    out->sequence = after;
    return true;
}

bool tl_nextion_diagnostics_uart_context_copy(const volatile TlNextionDiagnostics *d,
                                              uint8_t index, TlNextionUartErrorContext *out) {
    const volatile TlNextionUartErrorContext *context;
    uint32_t before, after;
    if (d == NULL || out == NULL || index >= TL_NEXTION_UART_ERROR_CONTEXT_CAPACITY) return false;
    context = &d->uart_contexts[index];
    before = context->sequence;
    if ((before & 1U) != 0U || before == 0U) return false;
    out->timestamp_us = context->timestamp_us;
    out->irq_sequence = context->irq_sequence;
    out->sr = context->sr;
    out->cr1 = context->cr1;
    out->cr3 = context->cr3;
    out->error_code = context->error_code;
    out->rx_state = context->rx_state;
    out->g_state = context->g_state;
    out->kind = context->kind;
    out->callback_linked = context->callback_linked;
    after = context->sequence;
    if (before != after || (after & 1U) != 0U) return false;
    out->sequence = after;
    return true;
}

static void tl_nextion_ack_capture_context(volatile TlNextionDiagnostics *d,
                                            const TlNextionAckCaptureInput *in) {
    d->ack_capture_context.trigger_timestamp_us = in->timestamp_us;
    d->ack_capture_context.ack_received_before_trigger = d->ack_received;
    d->ack_capture_context.tx_sequence = in->tx_sequence;
    d->ack_capture_context.tx_started_us = in->tx_started_us;
    d->ack_capture_context.tx_completed_us = in->tx_completed_us;
    d->ack_capture_context.ack_deadline_us = in->ack_deadline_us;
    d->ack_capture_context.uart_error_code = in->uart_error_code;
    d->ack_capture_context.parser_frame_length = in->parser_frame_length;
    d->ack_capture_context.parser_ff_count = in->parser_ff_count;
    d->ack_capture_context.tx_kind = in->tx_kind;
    d->ack_capture_context.tx_count = in->tx_count;
    d->ack_capture_context.flags = in->flags;
    d->ack_capture_context.consecutive_timeouts = d->ack_capture_consecutive_timeouts;
}

void tl_nextion_ack_capture_record(volatile TlNextionDiagnostics *d,
                                   TlNextionAckCaptureEventKind kind,
                                   const TlNextionAckCaptureInput *in) {
    volatile TlNextionAckCaptureEvent *event;
    uint32_t sequence;
    if (d == NULL || in == NULL) return;
    if (d->ack_capture_state == TL_NEXTION_ACK_CAPTURE_FROZEN) {
        ++d->ack_capture_ignored_after_freeze;
        return;
    }
    if (d->ack_capture_writing != 0U) {
        ++d->ack_capture_dropped;
        return;
    }
    d->ack_capture_writing = 1U;
    event = &d->ack_capture[d->ack_capture_head];
    sequence = d->ack_capture_sequence + 2U;
    if (sequence == 0U) sequence = 2U;
    event->sequence = sequence - 1U;
    event->timestamp_us = in->timestamp_us;
    event->tx_sequence = in->tx_sequence;
    event->parser_frame_length = in->parser_frame_length;
    event->kind = (uint8_t)kind;
    event->byte = in->byte;
    event->tx_kind = in->tx_kind;
    event->flags = in->flags;
    event->parser_ff_count = in->parser_ff_count;
    event->tx_count = in->tx_count;
    event->detail = in->detail;
    event->sequence = sequence;
    d->ack_capture_sequence = sequence;
    d->ack_capture_head = (uint8_t)((d->ack_capture_head + 1U) % TL_NEXTION_ACK_CAPTURE_CAPACITY);
    if (d->ack_capture_count < TL_NEXTION_ACK_CAPTURE_CAPACITY) {
        ++d->ack_capture_count;
    } else {
        ++d->ack_capture_overwritten;
    }

    if (kind == TL_NEXTION_ACK_CAPTURE_RX_BYTE) {
        d->ack_capture_context.last_rx_us = in->timestamp_us;
    } else if (kind == TL_NEXTION_ACK_CAPTURE_ACK_RECEIVED) {
        d->ack_capture_context.last_ack_us = in->timestamp_us;
        d->ack_capture_consecutive_timeouts = 0U;
        d->ack_capture_context.first_timeout_us = 0U;
        d->ack_capture_context.first_timeout_tx_sequence = 0U;
    } else if (kind == TL_NEXTION_ACK_CAPTURE_ACK_TIMEOUT) {
        if (d->ack_capture_consecutive_timeouts < UINT8_MAX) {
            ++d->ack_capture_consecutive_timeouts;
        }
        if (d->ack_capture_consecutive_timeouts == 1U) {
            d->ack_capture_context.first_timeout_us = in->timestamp_us;
            d->ack_capture_context.first_timeout_tx_sequence = in->tx_sequence;
            d->ack_capture_context.first_timeout_tx_started_us = in->tx_started_us;
            d->ack_capture_context.first_timeout_tx_completed_us = in->tx_completed_us;
            d->ack_capture_context.first_timeout_ack_deadline_us = in->ack_deadline_us;
            d->ack_capture_context.first_timeout_tx_kind = in->tx_kind;
            d->ack_capture_context.first_timeout_flags = in->flags;
        }
        if (d->ack_capture_state == TL_NEXTION_ACK_CAPTURE_ARMED &&
            d->ack_capture_consecutive_timeouts >= TL_NEXTION_ACK_CAPTURE_TRIGGER_TIMEOUTS) {
            tl_nextion_ack_capture_context(d, in);
            d->ack_capture_state = TL_NEXTION_ACK_CAPTURE_TRIGGERED;
            d->ack_capture_post_remaining = TL_NEXTION_ACK_CAPTURE_POST_TRIGGER_EVENTS;
        }
    }
    if (d->ack_capture_state == TL_NEXTION_ACK_CAPTURE_TRIGGERED &&
        kind != TL_NEXTION_ACK_CAPTURE_ACK_TIMEOUT) {
        /* A recovered link is itself part of the bounded post-trigger tail. */
        if (d->ack_capture_post_remaining != 0U) --d->ack_capture_post_remaining;
    } else if (d->ack_capture_state == TL_NEXTION_ACK_CAPTURE_TRIGGERED &&
               kind == TL_NEXTION_ACK_CAPTURE_ACK_TIMEOUT &&
               d->ack_capture_consecutive_timeouts > TL_NEXTION_ACK_CAPTURE_TRIGGER_TIMEOUTS) {
        if (d->ack_capture_post_remaining != 0U) --d->ack_capture_post_remaining;
    }
    if (d->ack_capture_state == TL_NEXTION_ACK_CAPTURE_TRIGGERED &&
        d->ack_capture_post_remaining == 0U) {
        d->ack_capture_state = TL_NEXTION_ACK_CAPTURE_FROZEN;
    }
    d->ack_capture_writing = 0U;
}

bool tl_nextion_ack_capture_copy(const volatile TlNextionDiagnostics *d,
                                 uint8_t index, TlNextionAckCaptureEvent *out) {
    const volatile TlNextionAckCaptureEvent *event;
    uint32_t before, after;
    if (d == NULL || out == NULL || index >= TL_NEXTION_ACK_CAPTURE_CAPACITY) return false;
    event = &d->ack_capture[index];
    before = event->sequence;
    if ((before & 1U) != 0U || before == 0U) return false;
    out->timestamp_us = event->timestamp_us;
    out->tx_sequence = event->tx_sequence;
    out->parser_frame_length = event->parser_frame_length;
    out->kind = event->kind;
    out->byte = event->byte;
    out->tx_kind = event->tx_kind;
    out->flags = event->flags;
    out->parser_ff_count = event->parser_ff_count;
    out->tx_count = event->tx_count;
    out->detail = event->detail;
    after = event->sequence;
    if (before != after || (after & 1U) != 0U) return false;
    out->sequence = after;
    return true;
}
