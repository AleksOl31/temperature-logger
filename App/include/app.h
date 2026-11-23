#ifndef TL_APP_H
#define TL_APP_H

#include "ds18b20.h"
#include "flash_diagnostic.h"
#include "telemetry_snapshot.h"

#include <stdint.h>

extern volatile uint32_t tl_diag_reset_request;
extern volatile uint32_t tl_diag_reset_ack_count;
extern volatile TlFlashDiagnosticMailbox tl_diag_flash_mailbox;
extern volatile TlFlashDiagnosticResult tl_diag_flash_result;
#if TL_ENABLE_FLASH_DIAGNOSTICS
extern volatile TlNormalCommitTiming tl_diag_normal_commit_timing;
extern volatile TlEraseOnlyDiagnosticMailbox tl_diag_erase_only_mailbox;
extern volatile TlEraseOnlyDiagnosticResult tl_diag_erase_only_result;
extern volatile TlConfigFillDiagnosticMailbox tl_diag_config_fill_mailbox;
extern volatile TlConfigFillDiagnosticResult tl_diag_config_fill_result;
#endif
extern volatile TlFlashDiagnosticPrepareSnapshot tl_diag_persist_prepare;
#if TL_ENABLE_FLASH_DIAGNOSTICS
extern volatile TlPreflightDiagnosticRequest tl_diag_preflight_request;
extern volatile TlPreflightDiagnosticResult tl_diag_preflight_result;
extern volatile TlPreflightDiagnosticSnapshot tl_diag_preflight_snapshot;
#endif

void tl_app_init(void);
void tl_app_poll(void);
void tl_app_stop(void);
uint32_t tl_app_monotonic_ms(void);
/* Non-owning view for immediate synchronous main-loop reads only.  Do not
   retain it across a later tl_app_poll() that may refresh the store. */
const TlTelemetrySnapshot *tl_app_telemetry_snapshot(void);
/* Stable caller-owned copy for a future packet encoder.  It neither captures
   new data nor accesses a hardware or transport subsystem. */
bool tl_app_telemetry_snapshot_copy(TlTelemetrySnapshot *out_snapshot);
void tl_app_process_diagnostic_requests(TlDs18b20Service *service);

#endif
