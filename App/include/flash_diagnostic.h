#ifndef TL_FLASH_DIAGNOSTIC_H
#define TL_FLASH_DIAGNOSTIC_H

#include "channel_model.h"

#include <stdbool.h>
#include <stdint.h>

#ifndef TL_ENABLE_FLASH_DIAGNOSTICS
#define TL_ENABLE_FLASH_DIAGNOSTICS 0
#endif

enum {
    TL_FLASH_DIAG_ARM_MAGIC = 0x464C5348U,     /* FLSH */
    TL_FLASH_DIAG_CONFIRM_MAGIC = 0x3C3A5A71U,
    TL_FLASH_DIAG_CANCEL_MAGIC = 0x43414E43U  /* CANC */
};

enum {
    TL_PREFLIGHT_DIAG_ARM_MAGIC = 0x50464C54U,     /* PFLT */
    TL_PREFLIGHT_DIAG_CONFIRM_MAGIC = 0x6A3C7E19U,
    TL_PREFLIGHT_DIAG_CANCEL_MAGIC = 0x5046434EU  /* PFCN */
};

#if TL_ENABLE_FLASH_DIAGNOSTICS
enum {
    TL_ERASE_ONLY_DIAG_ARM_MAGIC = 0x45523741U,     /* ER7A */
    TL_ERASE_ONLY_DIAG_CONFIRM_MAGIC = 0x7B51C2E4U,
    TL_ERASE_ONLY_DIAG_CANCEL_MAGIC = 0x45523743U,  /* ER7C */
    TL_FILL_DIAG_ARM_MAGIC = 0x46494C4CU,           /* FILL */
    TL_FILL_DIAG_CONFIRM_MAGIC = 0x1D72B64EU,
    TL_FILL_DIAG_CANCEL_MAGIC = 0x46434E4CU         /* FCNL */
};
#endif

typedef enum {
    TL_FLASH_DIAG_IDLE = 0U,
    TL_FLASH_DIAG_PENDING,
    TL_FLASH_DIAG_EXECUTING,
    TL_FLASH_DIAG_SUCCESS,
    TL_FLASH_DIAG_FAILED,
    TL_FLASH_DIAG_REJECTED,
    TL_FLASH_DIAG_CANCELLED
} TlFlashDiagnosticState;

enum {
    TL_FLASH_DIAG_RESULT_NONE = 0U,
    TL_FLASH_DIAG_RESULT_INVALID_REQUEST = 1U,
    TL_FLASH_DIAG_RESULT_WAIT_TIMEOUT = 2U,
    TL_FLASH_DIAG_RESULT_FLASH_DENIED = 3U,
    TL_FLASH_DIAG_RESULT_ERASE_FAILED = 4U,
    TL_FLASH_DIAG_RESULT_CONFLICT = 5U
};

typedef struct {
    uint32_t arm_magic;
    uint32_t confirm_magic;
    uint32_t cancel_magic;
    uint16_t request_id;
    uint8_t channel; /* 1..10 */
    uint8_t enabled; /* 0 or 1 */
    uint8_t rom[TL_DS18B20_ROM_SIZE];
    uint8_t name[TL_CHANNEL_NAME_MAX_BYTES + 1U];
} TlFlashDiagnosticMailbox;

typedef struct {
    TlFlashDiagnosticState state;
    uint32_t result;
    uint16_t request_id;
    uint32_t commit_elapsed_us;
    uint32_t program_elapsed_us;
    uint32_t verify_elapsed_us;
    uint32_t erase_elapsed_us;
} TlFlashDiagnosticResult;

#if TL_ENABLE_FLASH_DIAGNOSTICS
typedef struct {
    uint32_t arm_magic;
    uint32_t confirm_magic;
    uint32_t cancel_magic;
    uint16_t request_id;
} TlEraseOnlyDiagnosticMailbox;

typedef struct {
    TlFlashDiagnosticState state;
    uint32_t result;
    uint16_t request_id;
    uint32_t request_started_us;
    uint32_t prepare_ds18b20_us;
    uint32_t prepare_usart1_us;
    uint32_t erase_sector7_us;
    uint32_t resume_us;
    uint32_t total_us;
    uint32_t flash_error;
    bool services_resumed;
    bool flash_locked_after;
    bool pvd_configured;
    bool pvdo_active;
} TlEraseOnlyDiagnosticResult;

/* No count, address, sector or payload can be supplied by this mailbox.  The
 * application snapshots its already-restored committed configuration and can
 * append it only to the free tail of physical sector 6. */
typedef struct {
    uint32_t arm_magic;
    uint32_t confirm_magic;
    uint32_t cancel_magic;
    uint16_t request_id;
} TlConfigFillDiagnosticMailbox;

typedef struct {
    TlFlashDiagnosticState state;
    uint32_t result;
    uint16_t request_id;
    uint16_t initial_slot;
    uint16_t current_slot;
    uint16_t target_slot;
    uint16_t completed_writes;
    uint32_t last_generation;
    uint32_t last_error;
    uint32_t elapsed_us;
    bool flash_locked_after;
    bool pvd_configured;
    bool pvdo_active;
} TlConfigFillDiagnosticResult;
#endif

/* Observational timing for a normal Nextion-originated COMMIT.  All values
 * are TIM2 microseconds and use unsigned subtraction across one wrap. */
#if TL_ENABLE_FLASH_DIAGNOSTICS
typedef struct {
    uint32_t request_started_us;
    uint32_t prepare_ds18b20_us;
    uint32_t prepare_usart1_us;
    uint32_t prepare_both_us;
    uint32_t erase_spare_us;
    uint32_t program_cfg_us;
    uint32_t verify_cfg_us;
    uint32_t erase_old_us;
    uint32_t journal_total_us;
    uint32_t resume_us;
    uint32_t response_queued_us;
    bool active;
    bool rollover;
} TlNormalCommitTiming;
#endif

typedef enum {
    TL_PREFLIGHT_DIAG_IDLE = 0U,
    TL_PREFLIGHT_DIAG_PENDING,
    TL_PREFLIGHT_DIAG_READY,
    TL_PREFLIGHT_DIAG_TIMEOUT,
    TL_PREFLIGHT_DIAG_REJECTED,
    TL_PREFLIGHT_DIAG_CANCELLED
} TlPreflightDiagnosticState;

typedef struct {
    uint32_t arm_magic;
    uint32_t confirm_magic;
    uint32_t cancel_magic;
    uint16_t request_id;
} TlPreflightDiagnosticRequest;

typedef struct {
    TlPreflightDiagnosticState state;
    uint32_t result;
    uint16_t request_id;
    bool services_resumed;
} TlPreflightDiagnosticResult;

enum {
    TL_FLASH_PREPARE_DS_NOT_PAUSED = 1U << 0,
    TL_FLASH_PREPARE_UART_TX_BUSY = 1U << 1,
    TL_FLASH_PREPARE_UART_TX_QUEUED = 1U << 2,
    TL_FLASH_PREPARE_UART_ACK_WAIT = 1U << 3,
    TL_FLASH_PREPARE_UART_BINDING = 1U << 4,
    TL_FLASH_PREPARE_UART_SNAPSHOT = 1U << 5,
    TL_FLASH_PREPARE_UART_REFRESH = 1U << 6,
    TL_FLASH_PREPARE_UART_ACK_QUARANTINE = 1U << 7
};

typedef struct {
    uint16_t request_id;
    uint32_t pending_started_us, ds_prepare_us, ds_ready_us, uart_prepare_us;
    uint32_t uart_ready_us, both_ready_us, pending_exited_us, pending_wait_ms;
    uint32_t poll_count, ds_idle_transitions, tx_commands_after_prepare;
    uint32_t ack_timeouts, final_not_ready_bits, completion_code;
    uint32_t periodic_commands_dropped, snapshot_commands_dropped, periodic_acks_cancelled;
    uint32_t mandatory_messages_blocking, tx_last_complete_ms, quiescent_ms;
    uint8_t final_ds_state, final_tx_count;
    uint8_t final_uart_persistence_state;
    bool ds_ready_seen, uart_ready_seen, both_ready_seen, final_tx_busy;
    bool final_waiting_ack, final_snapshot_active, final_refresh_active;
    bool final_ack_quarantined;
} TlFlashDiagnosticPrepareSnapshot;

typedef struct {
    uint16_t request_id;
    uint32_t pending_started_us, ds_ready_us, uart_ready_us, both_ready_us;
    uint32_t pending_exited_us, pending_wait_ms, poll_count;
    uint32_t periodic_commands_dropped, periodic_acks_cancelled;
    uint32_t mandatory_messages_blocking, tx_last_complete_ms, quiescent_ms;
    uint32_t ack_quarantine_duration_ms, final_not_ready_bits, completion_code;
    uint8_t final_ds_state, final_tx_count, final_uart_persistence_state;
    bool ds_ready_seen, uart_ready_seen, both_ready_seen;
    bool final_tx_busy, final_waiting_ack, final_ack_quarantined;
    bool services_resumed;
} TlPreflightDiagnosticSnapshot;

typedef struct {
    bool consumed;
    bool pending;
    uint16_t last_request_id;
} TlFlashDiagnosticGate;

#if TL_ENABLE_FLASH_DIAGNOSTICS
typedef struct {
    bool consumed;
    bool pending;
    bool seen_request;
    uint16_t last_request_id;
} TlEraseOnlyDiagnosticGate;

typedef struct {
    bool consumed;
    bool pending;
    bool seen_request;
    uint16_t last_request_id;
} TlConfigFillDiagnosticGate;
#endif

typedef struct {
    bool pending;
    uint16_t last_request_id;
} TlPreflightDiagnosticGate;

void tl_flash_diagnostic_gate_init(TlFlashDiagnosticGate *gate);
bool tl_flash_diagnostic_validate(const TlFlashDiagnosticMailbox *mailbox,
                                  TlChannelConfiguration *configuration,
                                  uint8_t *channel_index);
bool tl_flash_diagnostic_start_pending(TlFlashDiagnosticGate *gate,
                                       const TlFlashDiagnosticMailbox *mailbox,
                                       bool feature_enabled,
                                       TlChannelConfiguration *configuration,
                                       uint8_t *channel_index,
                                       TlFlashDiagnosticResult *result);
bool tl_flash_diagnostic_begin_execute(TlFlashDiagnosticGate *gate,
                                       uint16_t request_id,
                                       TlFlashDiagnosticResult *result);
void tl_flash_diagnostic_cancel_pending(TlFlashDiagnosticGate *gate,
                                        uint16_t request_id,
                                        TlFlashDiagnosticResult *result);
void tl_flash_diagnostic_timeout_pending(TlFlashDiagnosticGate *gate,
                                         uint16_t request_id,
                                         TlFlashDiagnosticResult *result);
void tl_flash_diagnostic_finish(TlFlashDiagnosticGate *gate,
                                TlFlashDiagnosticResult *result, bool success,
                                uint32_t error);

/* A confirmed Flash mailbox is a competing owner only while it can still
 * enter (or is already in) the commit path.  A terminal old result must not
 * turn a later, independent preflight into a false conflict. */
bool tl_flash_diagnostic_request_claims_commit(const TlFlashDiagnosticMailbox *mailbox,
                                               TlFlashDiagnosticState state);
bool tl_flash_diagnostic_is_active(TlFlashDiagnosticState state);

#if TL_ENABLE_FLASH_DIAGNOSTICS
void tl_erase_only_diagnostic_gate_init(TlEraseOnlyDiagnosticGate *gate);
bool tl_erase_only_diagnostic_start_pending(TlEraseOnlyDiagnosticGate *gate,
                                            const TlEraseOnlyDiagnosticMailbox *mailbox,
                                            bool feature_enabled,
                                            TlEraseOnlyDiagnosticResult *result);
bool tl_erase_only_diagnostic_begin_execute(TlEraseOnlyDiagnosticGate *gate,
                                            uint16_t request_id,
                                            TlEraseOnlyDiagnosticResult *result);
void tl_erase_only_diagnostic_cancel_pending(TlEraseOnlyDiagnosticGate *gate,
                                             uint16_t request_id,
                                             TlEraseOnlyDiagnosticResult *result);
void tl_erase_only_diagnostic_timeout_pending(TlEraseOnlyDiagnosticGate *gate,
                                              uint16_t request_id,
                                              TlEraseOnlyDiagnosticResult *result);
void tl_erase_only_diagnostic_finish(TlEraseOnlyDiagnosticGate *gate,
                                     TlEraseOnlyDiagnosticResult *result,
                                     TlFlashDiagnosticState terminal_state,
                                     uint32_t code);
bool tl_erase_only_diagnostic_is_active(TlFlashDiagnosticState state);

void tl_config_fill_diagnostic_gate_init(TlConfigFillDiagnosticGate *gate);
bool tl_config_fill_diagnostic_start(TlConfigFillDiagnosticGate *gate,
                                     const TlConfigFillDiagnosticMailbox *mailbox,
                                     bool feature_enabled,
                                     TlConfigFillDiagnosticResult *result);
bool tl_config_fill_diagnostic_matches(const TlConfigFillDiagnosticGate *gate,
                                       const TlConfigFillDiagnosticMailbox *mailbox,
                                       uint16_t request_id);
void tl_config_fill_diagnostic_finish(TlConfigFillDiagnosticGate *gate,
                                      TlConfigFillDiagnosticResult *result,
                                      TlFlashDiagnosticState terminal_state,
                                      uint32_t code);
bool tl_config_fill_diagnostic_is_active(TlFlashDiagnosticState state);
#endif

void tl_preflight_diagnostic_gate_init(TlPreflightDiagnosticGate *gate);
bool tl_preflight_diagnostic_start(TlPreflightDiagnosticGate *gate,
                                   const TlPreflightDiagnosticRequest *request,
                                   bool feature_enabled,
                                   TlPreflightDiagnosticResult *result);
void tl_preflight_diagnostic_finish(TlPreflightDiagnosticGate *gate,
                                    TlPreflightDiagnosticResult *result,
                                    TlPreflightDiagnosticState terminal_state,
                                    uint32_t code);

#endif /* TL_FLASH_DIAGNOSTIC_H */
