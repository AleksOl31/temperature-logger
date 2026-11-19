#ifndef TL_NEXTION_DIAGNOSTICS_H
#define TL_NEXTION_DIAGNOSTICS_H

#include <stdbool.h>
#include <stdint.h>

enum {
    TL_NEXTION_DIAGNOSTIC_EVENT_CAPACITY = 16U,
    TL_NEXTION_UART_ERROR_CONTEXT_CAPACITY = 16U,
    /* 36 pre-trigger and 12 post-trigger records fit in 1,152 bytes. */
    TL_NEXTION_ACK_CAPTURE_CAPACITY = 48U,
    TL_NEXTION_ACK_CAPTURE_POST_TRIGGER_EVENTS = 12U,
    TL_NEXTION_ACK_CAPTURE_TRIGGER_TIMEOUTS = 3U
};

typedef enum {
    TL_NEXTION_DIAGNOSTIC_EVENT_ACK_TIMEOUT,
    TL_NEXTION_DIAGNOSTIC_EVENT_HAL_TX_START_ERROR,
    TL_NEXTION_DIAGNOSTIC_EVENT_HAL_RX_START_ERROR,
    TL_NEXTION_DIAGNOSTIC_EVENT_UART_IRQ_ERROR,
    TL_NEXTION_DIAGNOSTIC_EVENT_HAL_UART_ERROR,
    TL_NEXTION_DIAGNOSTIC_EVENT_INVALID_FRAME,
    TL_NEXTION_DIAGNOSTIC_EVENT_REMOTE_COMMAND_ERROR,
    TL_NEXTION_DIAGNOSTIC_EVENT_SNAPSHOT_ABORT
} TlNextionDiagnosticEventKind;

typedef enum {
    TL_NEXTION_ACK_CAPTURE_IDLE = 0U,
    TL_NEXTION_ACK_CAPTURE_ARMED,
    TL_NEXTION_ACK_CAPTURE_TRIGGERED,
    TL_NEXTION_ACK_CAPTURE_FROZEN
} TlNextionAckCaptureState;

typedef enum {
    TL_NEXTION_ACK_CAPTURE_RX_BYTE = 0U,
    TL_NEXTION_ACK_CAPTURE_TX_STARTED,
    TL_NEXTION_ACK_CAPTURE_TX_COMPLETED,
    TL_NEXTION_ACK_CAPTURE_ACK_RECEIVED,
    TL_NEXTION_ACK_CAPTURE_ACK_TIMEOUT,
    TL_NEXTION_ACK_CAPTURE_INVALID_FRAME,
    TL_NEXTION_ACK_CAPTURE_HAL_UART_ERROR,
    TL_NEXTION_ACK_CAPTURE_HAL_RX_RESTART_FAILURE
} TlNextionAckCaptureEventKind;

enum {
    TL_NEXTION_ACK_CAPTURE_TX_WAITING = 1U << 0,
    TL_NEXTION_ACK_CAPTURE_TX_BUSY = 1U << 1,
    TL_NEXTION_ACK_CAPTURE_RX_ARMED = 1U << 2
};

typedef enum {
    TL_NEXTION_SNAPSHOT_ABORT_NONE,
    TL_NEXTION_SNAPSHOT_ABORT_NEW_REQUEST,
    TL_NEXTION_SNAPSHOT_ABORT_ACK_TIMEOUT,
    TL_NEXTION_SNAPSHOT_ABORT_REMOTE_COMMAND_ERROR,
    TL_NEXTION_SNAPSHOT_ABORT_QUEUE_ERROR,
    TL_NEXTION_SNAPSHOT_ABORT_FLASH_PREPARE,
    TL_NEXTION_SNAPSHOT_ABORT_INTERNAL
} TlNextionSnapshotAbortReason;

enum {
    TL_NEXTION_UART_ERROR_PE = 1U << 0,
    TL_NEXTION_UART_ERROR_FE = 1U << 1,
    TL_NEXTION_UART_ERROR_NE = 1U << 2,
    TL_NEXTION_UART_ERROR_ORE = 1U << 3
};

typedef struct {
    uint32_t sequence;
    uint32_t timestamp_us;
    uint16_t step;
    uint8_t kind;
    uint8_t detail;
} TlNextionDiagnosticEvent;

typedef enum {
    TL_NEXTION_UART_CONTEXT_IRQ_ENTRY = 1U,
    TL_NEXTION_UART_CONTEXT_HAL_ERROR_CALLBACK = 2U
} TlNextionUartContextKind;

/* Raw USART1 context is retained instead of inferring an error category.
 * It is recorded only for IRQ entries that already contain an error flag. */
typedef struct {
    uint32_t sequence;
    uint32_t timestamp_us;
    uint32_t irq_sequence;
    uint32_t sr;
    uint32_t cr1;
    uint32_t cr3;
    uint32_t error_code;
    uint32_t rx_state;
    uint32_t g_state;
    uint8_t kind;
    uint8_t callback_linked;
} TlNextionUartErrorContext;

/* Snapshot of transport state supplied by the caller; it contains no pointers. */
typedef struct {
    uint32_t timestamp_us;
    uint32_t tx_sequence;
    uint32_t tx_started_us;
    uint32_t tx_completed_us;
    uint32_t ack_deadline_us;
    uint32_t uart_error_code;
    uint16_t parser_frame_length;
    uint8_t parser_ff_count;
    uint8_t tx_kind;
    uint8_t tx_count;
    uint8_t byte;
    uint8_t detail;
    uint8_t flags;
} TlNextionAckCaptureInput;

typedef struct {
    uint32_t sequence;
    uint32_t timestamp_us;
    uint32_t tx_sequence;
    uint16_t parser_frame_length;
    uint8_t kind;
    uint8_t byte;
    uint8_t tx_kind;
    uint8_t flags;
    uint8_t parser_ff_count;
    uint8_t tx_count;
    uint8_t detail;
} TlNextionAckCaptureEvent;

typedef struct {
    uint32_t trigger_timestamp_us;
    uint32_t ack_received_before_trigger;
    uint32_t first_timeout_us;
    uint32_t first_timeout_tx_sequence;
    uint32_t first_timeout_tx_started_us;
    uint32_t first_timeout_tx_completed_us;
    uint32_t first_timeout_ack_deadline_us;
    uint32_t tx_sequence;
    uint32_t tx_started_us;
    uint32_t tx_completed_us;
    uint32_t ack_deadline_us;
    uint32_t last_ack_us;
    uint32_t last_rx_us;
    uint32_t uart_error_code;
    uint16_t parser_frame_length;
    uint8_t parser_ff_count;
    uint8_t tx_kind;
    uint8_t first_timeout_tx_kind;
    uint8_t first_timeout_flags;
    uint8_t tx_count;
    uint8_t flags;
    uint8_t consecutive_timeouts;
} TlNextionAckCaptureContext;

/* The original fields intentionally remain first for debugger compatibility. */
typedef struct {
    uint32_t received_commands, invalid_frames, rx_overflows, uart_errors;
    uint32_t tx_commands, tx_errors, tx_retries, link_resets, link_recoveries;
    uint32_t temperature_updates, snapshot_requests, snapshot_completed, snapshot_aborted;
    uint32_t persistence_periodic_dropped, persistence_snapshot_dropped;
    uint32_t persistence_ack_cancelled, persistence_mandatory_blocked;
    uint32_t ack_received, ack_timeouts, hal_tx_start_errors, hal_rx_start_errors;
    uint32_t hal_uart_error_callbacks, uart_pe_errors, uart_fe_errors;
    uint32_t uart_ne_errors, uart_ore_errors;
    uint32_t uart_error_irq_entries, uart_error_callback_zero_code;
    uint32_t uart_error_callback_unlinked;
    uint32_t snapshot_abort_new_request, snapshot_abort_ack_timeout;
    uint32_t snapshot_abort_remote_command_error;
    uint32_t snapshot_abort_queue_error, snapshot_abort_flash_prepare;
    uint32_t snapshot_abort_internal;
    uint8_t last_snapshot_abort_reason, last_snapshot_abort_state;
    uint16_t last_snapshot_abort_step;
    uint32_t remote_command_errors, remote_command_error_orphans;
    uint8_t last_remote_command_error, last_remote_command_error_class;
    uint32_t event_sequence;
    uint8_t event_head, event_count;
    /* A writer never waits in an IRQ; a nested event is counted and dropped. */
    uint8_t event_writing;
    uint32_t event_dropped;
    TlNextionDiagnosticEvent events[TL_NEXTION_DIAGNOSTIC_EVENT_CAPACITY];
    uint32_t uart_context_sequence;
    uint8_t uart_context_head, uart_context_count, uart_context_writing;
    uint32_t uart_context_dropped, uart_context_overwritten;
    TlNextionUartErrorContext uart_contexts[TL_NEXTION_UART_ERROR_CONTEXT_CAPACITY];
    /* Independent raw transport flight recorder.  It is ARMED after init and
       freezes after three consecutive missed ACKs plus a bounded tail. */
    uint32_t ack_capture_sequence;
    uint32_t ack_capture_overwritten;
    uint32_t ack_capture_dropped;
    uint32_t ack_capture_ignored_after_freeze;
    uint8_t ack_capture_head, ack_capture_count, ack_capture_writing;
    uint8_t ack_capture_state, ack_capture_consecutive_timeouts;
    uint8_t ack_capture_post_remaining;
    TlNextionAckCaptureContext ack_capture_context;
    TlNextionAckCaptureEvent ack_capture[TL_NEXTION_ACK_CAPTURE_CAPACITY];
} TlNextionDiagnostics;

void tl_nextion_diagnostics_reset(volatile TlNextionDiagnostics *diagnostics);
void tl_nextion_diagnostics_event(volatile TlNextionDiagnostics *diagnostics,
                                  TlNextionDiagnosticEventKind kind,
                                  uint32_t timestamp_us, uint8_t detail,
                                  uint16_t step);
void tl_nextion_diagnostics_ack_received(volatile TlNextionDiagnostics *diagnostics);
void tl_nextion_diagnostics_ack_timeout(volatile TlNextionDiagnostics *diagnostics,
                                        uint32_t timestamp_us);
void tl_nextion_diagnostics_hal_tx_start_error(volatile TlNextionDiagnostics *diagnostics,
                                               uint8_t status, uint32_t timestamp_us);
void tl_nextion_diagnostics_hal_rx_start_error(volatile TlNextionDiagnostics *diagnostics,
                                               uint8_t status, uint32_t timestamp_us);
void tl_nextion_diagnostics_uart_error(volatile TlNextionDiagnostics *diagnostics,
                                       uint32_t error_mask, uint32_t timestamp_us);
uint32_t tl_nextion_diagnostics_uart_irq_entry(volatile TlNextionDiagnostics *diagnostics,
                                               uint32_t sr, uint32_t cr1, uint32_t cr3,
                                               uint32_t error_code, uint32_t rx_state,
                                               uint32_t g_state, uint32_t timestamp_us);
void tl_nextion_diagnostics_uart_error_callback(volatile TlNextionDiagnostics *diagnostics,
                                                uint32_t error_code, uint32_t error_mask,
                                                uint32_t rx_state,
                                                uint32_t g_state, uint32_t irq_sequence,
                                                uint32_t timestamp_us);
void tl_nextion_diagnostics_remote_command_error(volatile TlNextionDiagnostics *diagnostics,
                                                 bool matched, uint8_t code,
                                                 uint8_t tx_class,
                                                 uint32_t timestamp_us);
void tl_nextion_diagnostics_snapshot_abort(volatile TlNextionDiagnostics *diagnostics,
                                           TlNextionSnapshotAbortReason reason,
                                           uint8_t state, uint16_t step,
                                           uint32_t timestamp_us);
bool tl_nextion_diagnostics_event_copy(const volatile TlNextionDiagnostics *diagnostics,
                                       uint8_t index, TlNextionDiagnosticEvent *out);
bool tl_nextion_diagnostics_uart_context_copy(const volatile TlNextionDiagnostics *diagnostics,
                                              uint8_t index, TlNextionUartErrorContext *out);
void tl_nextion_ack_capture_record(volatile TlNextionDiagnostics *diagnostics,
                                   TlNextionAckCaptureEventKind kind,
                                   const TlNextionAckCaptureInput *input);
bool tl_nextion_ack_capture_copy(const volatile TlNextionDiagnostics *diagnostics,
                                 uint8_t index, TlNextionAckCaptureEvent *out);

#endif
