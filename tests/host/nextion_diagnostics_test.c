#include "nextion_diagnostics.h"

#include <assert.h>
#include <limits.h>

static TlNextionAckCaptureInput capture_input(uint32_t timestamp, uint32_t tx_sequence) {
    TlNextionAckCaptureInput input = {0};
    input.timestamp_us = timestamp;
    input.tx_sequence = tx_sequence;
    input.tx_started_us = timestamp - 20U;
    input.tx_completed_us = timestamp - 10U;
    input.ack_deadline_us = timestamp + 500000U;
    input.parser_frame_length = 2U;
    input.parser_ff_count = 1U;
    input.tx_kind = 1U;
    input.tx_count = 1U;
    input.flags = TL_NEXTION_ACK_CAPTURE_TX_WAITING | TL_NEXTION_ACK_CAPTURE_RX_ARMED;
    return input;
}

int main(void) {
    TlNextionDiagnostics d;
    tl_nextion_diagnostics_reset(&d);
    tl_nextion_diagnostics_event(&d, TL_NEXTION_DIAGNOSTIC_EVENT_HAL_TX_START_ERROR, 10U, 0U, 0U);
    assert(d.event_count == 1U && d.events[0].timestamp_us == 10U);
    { TlNextionDiagnosticEvent copy; assert(tl_nextion_diagnostics_event_copy(&d, 0U, &copy)); assert(copy.timestamp_us == 10U); }
    ++d.events[0].sequence; /* Simulate a reader arriving while a writer owns the slot. */
    { TlNextionDiagnosticEvent copy; assert(!tl_nextion_diagnostics_event_copy(&d, 0U, &copy)); }
    ++d.events[0].sequence;
    d.event_writing = 1U;
    tl_nextion_diagnostics_event(&d, TL_NEXTION_DIAGNOSTIC_EVENT_INVALID_FRAME, 99U, 0U, 0U);
    assert(d.event_dropped == 1U && d.event_count == 1U);
    d.event_writing = 0U;
    tl_nextion_diagnostics_ack_received(&d);
    tl_nextion_diagnostics_ack_timeout(&d, 11U);
    tl_nextion_diagnostics_hal_tx_start_error(&d, 2U, 12U);
    tl_nextion_diagnostics_hal_rx_start_error(&d, 3U, 13U);
    assert(d.ack_received == 1U && d.ack_timeouts == 1U &&
           d.hal_tx_start_errors == 1U && d.hal_rx_start_errors == 1U);
    tl_nextion_diagnostics_uart_error(&d, TL_NEXTION_UART_ERROR_PE | TL_NEXTION_UART_ERROR_ORE, 14U);
    assert(d.hal_uart_error_callbacks == 1U && d.uart_pe_errors == 1U &&
           d.uart_ore_errors == 1U && d.uart_fe_errors == 0U);
    tl_nextion_diagnostics_reset(&d);
    {
        TlNextionUartErrorContext entry, callback;
        uint32_t irq_sequence = tl_nextion_diagnostics_uart_irq_entry(
            &d, 0x0000000AU, 0x00000120U, 0x00000001U, 0U, 0x22U, 0x21U, 20U);
        assert(irq_sequence != 0U && d.uart_error_irq_entries == 1U);
        tl_nextion_diagnostics_uart_error_callback(
            &d, 0x0000000CU, TL_NEXTION_UART_ERROR_FE | TL_NEXTION_UART_ERROR_ORE,
            0x20U, 0x21U, irq_sequence, 21U);
        assert(d.hal_uart_error_callbacks == 1U && d.uart_fe_errors == 1U &&
               d.uart_ore_errors == 1U && d.uart_error_callback_unlinked == 0U);
        assert(d.uart_context_count == 2U);
        assert(tl_nextion_diagnostics_uart_context_copy(&d, 0U, &entry));
        assert(tl_nextion_diagnostics_uart_context_copy(&d, 1U, &callback));
        assert(entry.kind == TL_NEXTION_UART_CONTEXT_IRQ_ENTRY &&
               entry.sr == 0x0000000AU && entry.cr1 == 0x00000120U &&
               entry.cr3 == 0x00000001U);
        assert(callback.kind == TL_NEXTION_UART_CONTEXT_HAL_ERROR_CALLBACK &&
               callback.callback_linked == 1U && callback.irq_sequence == irq_sequence &&
               callback.sr == entry.sr && callback.error_code == 0x0000000CU);
    }
    tl_nextion_diagnostics_uart_error_callback(&d, 0U, 0U, 0x20U, 0x20U, 0U, 22U);
    assert(d.uart_error_callback_zero_code == 1U &&
           d.uart_error_callback_unlinked == 1U && d.hal_uart_error_callbacks == 2U &&
           d.uart_ore_errors == 1U && d.uart_fe_errors == 1U);
    d.uart_context_writing = 1U;
    assert(tl_nextion_diagnostics_uart_irq_entry(&d, 1U, 2U, 3U, 4U, 5U, 6U, 23U) == 0U);
    assert(d.uart_context_dropped == 1U);
    d.uart_context_writing = 0U;
    for (uint32_t i = 0U; i < TL_NEXTION_UART_ERROR_CONTEXT_CAPACITY + 1U; ++i) {
        (void)tl_nextion_diagnostics_uart_irq_entry(&d, i, i + 1U, i + 2U,
                                                    i + 3U, i + 4U, i + 5U, 30U + i);
    }
    assert(d.uart_context_count == TL_NEXTION_UART_ERROR_CONTEXT_CAPACITY &&
           d.uart_context_overwritten == 4U);
    ++d.uart_contexts[0].sequence;
    { TlNextionUartErrorContext copy;
      assert(!tl_nextion_diagnostics_uart_context_copy(&d, 0U, &copy)); }
    ++d.uart_contexts[0].sequence;
    tl_nextion_diagnostics_snapshot_abort(&d, TL_NEXTION_SNAPSHOT_ABORT_ACK_TIMEOUT, 1U, 42U, 15U);
    assert(d.snapshot_aborted == 1U && d.snapshot_abort_ack_timeout == 1U &&
           d.last_snapshot_abort_step == 42U);
    tl_nextion_diagnostics_snapshot_abort(&d, TL_NEXTION_SNAPSHOT_ABORT_NEW_REQUEST, 1U, 43U, 16U);
    tl_nextion_diagnostics_snapshot_abort(&d, TL_NEXTION_SNAPSHOT_ABORT_QUEUE_ERROR, 1U, 44U, 17U);
    tl_nextion_diagnostics_snapshot_abort(&d, TL_NEXTION_SNAPSHOT_ABORT_FLASH_PREPARE, 1U, 45U, 18U);
    assert(d.snapshot_aborted == 4U && d.snapshot_abort_new_request == 1U &&
           d.snapshot_abort_queue_error == 1U && d.snapshot_abort_flash_prepare == 1U);
    for (uint32_t i = 0U; i < 20U; ++i)
        tl_nextion_diagnostics_event(&d, TL_NEXTION_DIAGNOSTIC_EVENT_INVALID_FRAME, i, 0U, 0U);
    assert(d.event_count == TL_NEXTION_DIAGNOSTIC_EVENT_CAPACITY);

    /* The ACK flight recorder is passive: ordinary ACKs reset the streak. */
    tl_nextion_diagnostics_reset(&d);
    d.ack_capture_state = TL_NEXTION_ACK_CAPTURE_ARMED;
    {
        TlNextionAckCaptureInput input = capture_input(100U, 7U);
        input.byte = 0x01U;
        tl_nextion_ack_capture_record(&d, TL_NEXTION_ACK_CAPTURE_RX_BYTE, &input);
        tl_nextion_ack_capture_record(&d, TL_NEXTION_ACK_CAPTURE_ACK_RECEIVED, &input);
        tl_nextion_ack_capture_record(&d, TL_NEXTION_ACK_CAPTURE_ACK_TIMEOUT, &input);
        assert(d.ack_capture_state == TL_NEXTION_ACK_CAPTURE_ARMED);
        assert(d.ack_capture_consecutive_timeouts == 1U);
        tl_nextion_ack_capture_record(&d, TL_NEXTION_ACK_CAPTURE_ACK_RECEIVED, &input);
        assert(d.ack_capture_consecutive_timeouts == 0U);
        assert(d.ack_capture_context.last_rx_us == 100U &&
               d.ack_capture_context.last_ack_us == 100U);
    }

    /* Two missed acknowledgements followed by ACK remain armed. */
    tl_nextion_diagnostics_reset(&d);
    d.ack_capture_state = TL_NEXTION_ACK_CAPTURE_ARMED;
    for (uint32_t i = 0U; i < 2U; ++i) {
        TlNextionAckCaptureInput input = capture_input(500U + i, 9U);
        tl_nextion_ack_capture_record(&d, TL_NEXTION_ACK_CAPTURE_ACK_TIMEOUT, &input);
    }
    {
        TlNextionAckCaptureInput input = capture_input(502U, 9U);
        tl_nextion_ack_capture_record(&d, TL_NEXTION_ACK_CAPTURE_ACK_RECEIVED, &input);
    }
    assert(d.ack_capture_state == TL_NEXTION_ACK_CAPTURE_ARMED &&
           d.ack_capture_consecutive_timeouts == 0U &&
           d.ack_capture_context.first_timeout_us == 0U);

    /* Three consecutive timeouts retain the prehistory and a bounded tail. */
    tl_nextion_diagnostics_reset(&d);
    d.ack_capture_state = TL_NEXTION_ACK_CAPTURE_ARMED;
    for (uint32_t i = 0U; i < 3U; ++i) {
        TlNextionAckCaptureInput input = capture_input(1000U + i, 11U);
        tl_nextion_ack_capture_record(&d, TL_NEXTION_ACK_CAPTURE_ACK_TIMEOUT, &input);
    }
    assert(d.ack_capture_state == TL_NEXTION_ACK_CAPTURE_TRIGGERED);
    assert(d.ack_capture_context.trigger_timestamp_us == 1002U &&
           d.ack_capture_context.tx_sequence == 11U &&
           d.ack_capture_context.first_timeout_us == 1000U &&
           d.ack_capture_context.first_timeout_tx_sequence == 11U &&
           d.ack_capture_context.consecutive_timeouts == 3U);
    {
        TlNextionAckCaptureInput input = capture_input(1500U, 11U);
        tl_nextion_ack_capture_record(&d, TL_NEXTION_ACK_CAPTURE_ACK_RECEIVED, &input);
        assert(d.ack_capture_state == TL_NEXTION_ACK_CAPTURE_TRIGGERED &&
               d.ack_capture_consecutive_timeouts == 0U);
    }
    for (uint32_t i = 0U; i < TL_NEXTION_ACK_CAPTURE_POST_TRIGGER_EVENTS - 1U; ++i) {
        TlNextionAckCaptureInput input = capture_input(2000U + i, 12U);
        tl_nextion_ack_capture_record(&d, TL_NEXTION_ACK_CAPTURE_RX_BYTE, &input);
    }
    assert(d.ack_capture_state == TL_NEXTION_ACK_CAPTURE_FROZEN);
    {
        TlNextionAckCaptureEvent copy;
        uint32_t frozen_sequence = d.ack_capture_sequence;
        TlNextionAckCaptureInput input = capture_input(3000U, 13U);
        tl_nextion_ack_capture_record(&d, TL_NEXTION_ACK_CAPTURE_ACK_TIMEOUT, &input);
        assert(d.ack_capture_sequence == frozen_sequence &&
               d.ack_capture_ignored_after_freeze == 1U);
        assert(tl_nextion_ack_capture_copy(&d, 0U, &copy) ||
               tl_nextion_ack_capture_copy(&d, 1U, &copy));
    }

    /* With no later RX bytes, repeated timeouts alone still freeze the capture. */
    tl_nextion_diagnostics_reset(&d);
    d.ack_capture_state = TL_NEXTION_ACK_CAPTURE_ARMED;
    for (uint32_t i = 0U; i < TL_NEXTION_ACK_CAPTURE_TRIGGER_TIMEOUTS +
                              TL_NEXTION_ACK_CAPTURE_POST_TRIGGER_EVENTS; ++i) {
        TlNextionAckCaptureInput input = capture_input(4000U + i, 15U);
        tl_nextion_ack_capture_record(&d, TL_NEXTION_ACK_CAPTURE_ACK_TIMEOUT, &input);
    }
    assert(d.ack_capture_state == TL_NEXTION_ACK_CAPTURE_FROZEN &&
           d.ack_capture_context.first_timeout_us == 4000U);

    /* Overflow keeps a bounded latest window and a nested writer never waits. */
    tl_nextion_diagnostics_reset(&d);
    d.ack_capture_state = TL_NEXTION_ACK_CAPTURE_ARMED;
    for (uint32_t i = 0U; i < TL_NEXTION_ACK_CAPTURE_CAPACITY + 2U; ++i) {
        TlNextionAckCaptureInput input = capture_input(UINT32_MAX - i, i + 1U);
        tl_nextion_ack_capture_record(&d, TL_NEXTION_ACK_CAPTURE_RX_BYTE, &input);
    }
    assert(d.ack_capture_count == TL_NEXTION_ACK_CAPTURE_CAPACITY &&
           d.ack_capture_overwritten == 2U);
    d.ack_capture_writing = 1U;
    {
        TlNextionAckCaptureInput input = capture_input(42U, 1U);
        tl_nextion_ack_capture_record(&d, TL_NEXTION_ACK_CAPTURE_HAL_UART_ERROR, &input);
    }
    assert(d.ack_capture_dropped == 1U);
    return 0;
}
