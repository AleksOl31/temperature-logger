#include "app.h"

#include "ds18b20.h"
#include "device_identity.h"
#include "galileosky_delivery.h"
#include "poll_indicator.h"
#include "nextion_stm32.h"
#include "channel_model.h"
#include "channel_service.h"
#include "config_journal.h"
#include "flash_stm32.h"
#include "flash_diagnostic.h"
#include "microsecond_time.h"
#include "telemetry_snapshot_store.h"
#include "measurement_cycle.h"
#include "utc_runtime.h"
#include "utc_setup_session.h"
#include "utc_arm_trace.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

volatile uint32_t tl_diag_reset_request;
volatile uint32_t tl_diag_reset_ack_count;
volatile TlFlashDiagnosticMailbox tl_diag_flash_mailbox;
volatile TlFlashDiagnosticResult tl_diag_flash_result;
volatile TlFlashDiagnosticPrepareSnapshot tl_diag_persist_prepare;
#if TL_ENABLE_FLASH_DIAGNOSTICS
volatile TlNormalCommitTiming tl_diag_normal_commit_timing;
volatile TlEraseOnlyDiagnosticMailbox tl_diag_erase_only_mailbox;
volatile TlEraseOnlyDiagnosticResult tl_diag_erase_only_result;
volatile TlConfigFillDiagnosticMailbox tl_diag_config_fill_mailbox;
volatile TlConfigFillDiagnosticResult tl_diag_config_fill_result;
volatile TlPreflightDiagnosticRequest tl_diag_preflight_request;
volatile TlPreflightDiagnosticResult tl_diag_preflight_result;
volatile TlPreflightDiagnosticSnapshot tl_diag_preflight_snapshot;
#endif

void tl_app_process_diagnostic_requests(TlDs18b20Service *service) {
    if (service != NULL && tl_diag_reset_request != 0U) {
        tl_ds18b20_reset_temperature_statistics(service);
        tl_diag_reset_request = 0U;
        ++tl_diag_reset_ack_count;
    }
}

#ifdef TL_TARGET_STM32
#include "main.h"
#include "onewire_stm32.h"
#include "rs485_stm32.h"
#include "rtc_stm32.h"
#if TL_ENABLE_RTC_BOOTSTRAP_COMMISSIONING
#include "rtc_commissioning.h"
#endif
#if TL_ENABLE_RS485_H2_TEST_MODE
#include "rs485_h2_test.h"
#endif

static TlDs18b20Service ds18b20_service;
static TlChannelModel channel_model;
static TlTelemetrySnapshotStore telemetry_snapshot_store;
static TlMeasurementCycle measurement_cycle;
#if TL_ENABLE_GALILEOSKY_TX
static TlGalileoskyDelivery galileosky_delivery;
/* Read-only RAM snapshot for a later GDB inspection; it never commands UART,
 * RTC, Flash or the packet service. */
volatile TlGalileoskyDeliveryDiagnostics tl_galileosky_delivery_diag_snapshot;
#endif
#if !TL_ENABLE_UTC_SETUP_COMMISSIONING
static TlRtcAdapter utc_rtc_adapter;
static TlUtcRuntime utc_runtime;

static uint32_t tl_app_utc_monotonic_now(void *context) {
    (void)context;
    return HAL_GetTick();
}
#endif
#if TL_ENABLE_UTC_SETUP_COMMISSIONING
static TlRtcAdapter utc_setup_rtc_adapter;
static TlUtcSetupSession utc_setup_session;
static TlRtcTrustState utc_setup_last_trust;
volatile uint32_t tl_utc_setup_diag_version;
volatile uint32_t tl_utc_setup_diag_attempt;
volatile uint32_t tl_utc_setup_diag_step;
volatile uint32_t tl_utc_setup_diag_result;
volatile uint32_t tl_utc_setup_diag_pwr_clock_enabled;
volatile uint32_t tl_utc_setup_diag_dbp_before;
volatile uint32_t tl_utc_setup_diag_dbp_after;
volatile uint32_t tl_utc_setup_diag_dbp_ready;
volatile uint32_t tl_utc_setup_diag_expected_value;
volatile uint32_t tl_utc_setup_diag_observed_value;
volatile uint32_t tl_utc_setup_diag_last_successful_step;

static uint32_t tl_app_utc_monotonic_now(void *context) {
    (void)context;
    return HAL_GetTick();
}

static const char *tl_app_utc_trust_name(TlRtcTrustState state) {
    switch (state) {
    case TL_RTC_TRUST_VERIFYING: return "VERIFYING";
    case TL_RTC_TRUST_TRUSTED: return "TRUSTED";
    case TL_RTC_TRUST_FAULT: return "FAULT";
    case TL_RTC_TRUST_UNTRUSTED:
    case TL_RTC_TRUST_UNINITIALIZED:
    default: return "UNTRUSTED";
    }
}

static const char *tl_app_utc_trust_status(TlRtcTrustState state) {
    switch (state) {
    case TL_RTC_TRUST_VERIFYING: return "RTC verification pending";
    case TL_RTC_TRUST_TRUSTED: return "UTC trusted";
    case TL_RTC_TRUST_FAULT: return "RTC trust fault";
    case TL_RTC_TRUST_UNTRUSTED:
    case TL_RTC_TRUST_UNINITIALIZED:
    default: return "RTC untrusted";
    }
}

static const char *tl_app_utc_setup_status_name(TlRtcAdapterStatus status) {
    switch (status) {
    case TL_RTC_ADAPTER_OK: return "RTC written";
    case TL_RTC_ADAPTER_DBP_NOT_READY: return "DBP not ready";
    case TL_RTC_ADAPTER_BKP1_WRITE_FAILED: return "BKP1 write failed";
    case TL_RTC_ADAPTER_BKP1_READBACK_FAILED: return "BKP1 readback failed";
    case TL_RTC_ADAPTER_BKP1_READBACK_MISMATCH: return "BKP1 readback mismatch";
    case TL_RTC_ADAPTER_BKP2_WRITE_FAILED: return "BKP2 write failed";
    case TL_RTC_ADAPTER_BKP2_READBACK_FAILED: return "BKP2 readback failed";
    case TL_RTC_ADAPTER_BKP2_READBACK_MISMATCH: return "BKP2 readback mismatch";
    case TL_RTC_ADAPTER_BKP0_INVALIDATE_WRITE_FAILED: return "BKP0 clear failed";
    case TL_RTC_ADAPTER_BKP0_INVALIDATE_READBACK_FAILED: return "BKP0 clear read failed";
    case TL_RTC_ADAPTER_BKP0_INVALIDATE_READBACK_MISMATCH: return "BKP0 clear mismatch";
    case TL_RTC_ADAPTER_BKP0_WRITE_FAILED: return "BKP0 commit failed";
    case TL_RTC_ADAPTER_BKP0_READBACK_FAILED: return "BKP0 readback failed";
    case TL_RTC_ADAPTER_BKP0_READBACK_MISMATCH: return "BKP0 readback mismatch";
    case TL_RTC_ADAPTER_CALENDAR_WRITE_FAILED: return "RTC calendar failed";
    case TL_RTC_ADAPTER_CALENDAR_VERIFY_FAILED: return "RTC verify failed";
    case TL_RTC_ADAPTER_NOT_AUTHORIZED: return "SET not authorized";
    default: return "RTC setup failed";
    }
}

static void tl_app_utc_publish_setup_diagnostics(void) {
    TlRtcSetupDiagnostics diagnostics;

    tl_rtc_adapter_get_last_setup_diagnostics(&utc_setup_rtc_adapter, &diagnostics);
    tl_utc_setup_diag_version = diagnostics.version;
    tl_utc_setup_diag_attempt = diagnostics.attempt;
    tl_utc_setup_diag_step = diagnostics.step;
    tl_utc_setup_diag_result = diagnostics.result;
    tl_utc_setup_diag_pwr_clock_enabled = diagnostics.pwr_clock_enabled;
    tl_utc_setup_diag_dbp_before = diagnostics.dbp_before;
    tl_utc_setup_diag_dbp_after = diagnostics.dbp_after;
    tl_utc_setup_diag_dbp_ready = diagnostics.dbp_ready;
    tl_utc_setup_diag_expected_value = diagnostics.expected_value;
    tl_utc_setup_diag_observed_value = diagnostics.observed_value;
    tl_utc_setup_diag_last_successful_step = diagnostics.last_successful_step;
}

static void tl_app_utc_setup_line(const char *line, void *context) {
    TlUtcSetupSessionReply reply;
    char nonce[16];
    const char *state;
    const char *info = "Rejected";
    (void)context;
#if TL_ENABLE_UTC_SETUP_COMMISSIONING
    if (line != NULL && strcmp(line, "UTC,ARM") == 0) {
        tl_utc_arm_trace_dispatch(HAL_GetTick());
    }
#endif
    tl_utc_setup_session_handle(&utc_setup_session, line, &reply);
#if TL_ENABLE_UTC_SETUP_COMMISSIONING
    if (line != NULL && strcmp(line, "UTC,ARM") == 0) {
        tl_utc_arm_trace_session((uint8_t)reply.command.code, reply.command.nonce,
                                 HAL_GetTick());
    }
#endif
    state = tl_app_utc_trust_name(reply.time.trust_state);
    nonce[0] = '\0';
    if (reply.command.code == TL_UTC_SERVICE_REPLY_ARMED) {
        (void)snprintf(nonce, sizeof(nonce), "%lu", (unsigned long)reply.command.nonce);
        state = "ARMED";
        info = "Confirm UTC";
    } else if (reply.command.code == TL_UTC_SERVICE_REPLY_SET_AUTHORIZED) {
        tl_app_utc_publish_setup_diagnostics();
        if (reply.setup_status == TL_RTC_ADAPTER_OK) {
            state = "VERIFYING";
            info = tl_app_utc_setup_status_name(reply.setup_status);
        } else {
            info = tl_app_utc_setup_status_name(reply.setup_status);
        }
    } else if (reply.command.code == TL_UTC_SERVICE_REPLY_EXPIRED) {
        info = "Authorization expired";
    } else if (reply.command.code == TL_UTC_SERVICE_REPLY_TIMESTAMP_INVALID) {
        info = "UTC out of range";
    } else if (reply.command.code == TL_UTC_SERVICE_REPLY_CALENDAR_INVALID) {
        info = "Invalid UTC calendar";
    } else if (reply.command.code == TL_UTC_SERVICE_REPLY_NONCE_MISMATCH) {
        info = "Nonce mismatch";
    } else if (reply.command.code == TL_UTC_SERVICE_REPLY_NOT_ARMED) {
        info = "Request authorization";
    } else if (reply.command.code == TL_UTC_SERVICE_REPLY_SYNTAX_ERROR) {
        info = "Invalid command";
    }
    tl_nextion_stm32_publish_utc_setup(
        state, info, nonce, reply.authorization_remaining_ms / 1000U);
}
#endif
#if TL_ENABLE_RTC_BOOTSTRAP_COMMISSIONING
static TlRtcAdapter commissioning_rtc_adapter;
static TlRtcCommissioning rtc_commissioning;

static TlRtcAdapterStatus tl_app_execute_rtc_commissioning(
    TlRtcCommissioning *commissioning, void *context) {
    TlRtcAdapter *adapter = context;
    TlRtcAdapterStatus status;
    if (commissioning == NULL || adapter == NULL) return TL_RTC_ADAPTER_INVALID_ARGUMENT;
    commissioning->initial_bdcr_valid =
        adapter->ops.read_bdcr(adapter->ops.context, &commissioning->initial_bdcr);
    status = tl_rtc_adapter_bootstrap(adapter, true);
    commissioning->final_bdcr_valid =
        adapter->ops.read_bdcr(adapter->ops.context, &commissioning->final_bdcr);
    commissioning->lse_ready_after_attempt = commissioning->final_bdcr_valid &&
                                               commissioning->final_bdcr.lse_ready;
    commissioning->prescalers_configured = status == TL_RTC_ADAPTER_OK;
    return status;
}

static bool tl_app_user_button_pressed(void) {
    const bool pc13_is_high =
        HAL_GPIO_ReadPin(USER_BUTTON_GPIO_Port, USER_BUTTON_Pin) == GPIO_PIN_SET;
    return tl_rtc_commissioning_pressed_from_pc13_level(pc13_is_high);
}
#endif
#if TL_ENABLE_RS485_TEST_MODE
static uint8_t rs485_test_medium[32];
static uint8_t rs485_test_maximum[TL_RS485_TX_MAX_BYTES];
static const uint8_t rs485_test_one[] = { 0xD3U };
static const uint8_t rs485_test_short[] = { 0x9AU, 0x00U, 0xFFU, 0x5CU, 0xE1U };
#endif
#if TL_ENABLE_RS485_H2_TEST_MODE
static TlRs485H2Test rs485_h2_test;
#endif
static TlChannelService channel_service;
static TlPollIndicator poll_indicator;
static TlFlashStm32 config_flash;
static TlConfigJournal config_journal;
static TlConfigJournalDiagnostics config_journal_diagnostics;
static uint32_t config_save_deferred_cycles;
static TlFlashDiagnosticGate flash_diagnostic_gate;
static bool flash_diagnostic_commit_armed;
static bool normal_commit_armed;
static uint32_t normal_commit_pending_started_ms;
static bool normal_commit_reply_pending;
static TlBindingReply normal_commit_reply;

/* This is presentation only: the observable runtime owns the snapshot and
 * this bridge neither initializes the backup domain nor invokes SET. */
static void tl_app_publish_utc_clock(void) {
    TlUtcRuntimeDiagnostics diagnostics;
    bool calendar_valid;
#if !TL_ENABLE_UTC_SETUP_COMMISSIONING
    tl_utc_runtime_get_diagnostics(&utc_runtime, &diagnostics);
#else
    tl_utc_setup_session_get_diagnostics(&utc_setup_session, &diagnostics);
#endif
    calendar_valid = diagnostics.initialized &&
                     diagnostics.time.adapter_status == TL_RTC_ADAPTER_OK &&
                     tl_rtc_calendar_is_valid(&diagnostics.time.calendar);
    tl_nextion_stm32_publish_utc_clock(&diagnostics.time.calendar,
                                       diagnostics.time.trust_state,
                                       calendar_valid, HAL_GetTick());
}

/* A common Convert T serves all ROM reads in this cycle.  The timestamp is
 * the first foreground observation of conversion readiness, rather than a
 * hardware edge or an individual ROM-read time. */
static TlUtcTimeService *tl_app_measurement_time_service(void) {
#if TL_ENABLE_UTC_SETUP_COMMISSIONING
    return &utc_setup_session.runtime.service;
#else
    return &utc_runtime.service;
#endif
}

static void tl_app_measurement_cycle_started(void *context, uint32_t now_ms) {
    (void)context;
    tl_poll_indicator_cycle_started(&poll_indicator, now_ms);
    (void)tl_measurement_cycle_begin_conversion(&measurement_cycle, now_ms);
}

static void tl_app_measurement_conversion_complete(void *context, uint32_t now_ms) {
    TlUtcTimeService *time = tl_app_measurement_time_service();
    TlRtcTrustState trust_state = TL_RTC_TRUST_UNINITIALIZED;
    uint32_t utc_seconds = 0U;
    uint32_t generation = 0U;
    bool utc_valid = false;

    (void)context;
    if (time != NULL) {
        trust_state = time->trust.state;
        if (trust_state == TL_RTC_TRUST_TRUSTED &&
            tl_utc_time_service_lookup(time, now_ms, &utc_seconds)) {
            utc_valid = true;
            generation = time->anchor.generation;
        }
    }
    (void)tl_measurement_cycle_conversion_complete(&measurement_cycle, now_ms,
                                                   trust_state, utc_valid,
                                                   utc_seconds, generation);
}

static void tl_app_measurement_device_read(void *context, const TlDs18b20Rom *rom,
                                           bool success) {
    (void)context;
    if (rom == NULL) return;
    for (uint8_t channel = 0U; channel < TL_LOGICAL_CHANNEL_COUNT; ++channel) {
        const TlChannelConfiguration *configuration = &channel_model.committed[channel];
        if (configuration->assigned &&
            memcmp(configuration->rom.bytes, rom->bytes, TL_DS18B20_ROM_SIZE) == 0) {
            (void)tl_measurement_cycle_record_read(&measurement_cycle, channel, success);
        }
    }
}

static void tl_app_measurement_cycle_finished(void *context,
                                              bool conversion_completed) {
    (void)context;
    if (conversion_completed) {
        if (tl_measurement_cycle_finish(&measurement_cycle)) {
#if TL_ENABLE_GALILEOSKY_TX
            TlTelemetrySnapshot snapshot;
            const TlMeasurementCycleMetadata *metadata =
                tl_measurement_cycle_completed_metadata(&measurement_cycle);
            const char *imei = tl_device_identity_get();

            /* This callback is after the final ROM read.  Capturing here
             * prevents a prior-cycle value or a later UI refresh from being
             * associated with this cycle's immutable UTC metadata. */
            tl_telemetry_snapshot_capture_cycle(&snapshot, &channel_model,
                                                &measurement_cycle, HAL_GetTick());
            if (metadata != NULL) {
                (void)tl_galileosky_delivery_submit(&galileosky_delivery,
                                                     &snapshot, metadata, imei);
            }
#endif
        }
    } else {
        tl_measurement_cycle_abort(&measurement_cycle);
    }
}
#if TL_ENABLE_FLASH_DIAGNOSTICS
static TlConfigJournalTiming config_journal_timing;
static uint32_t flash_diagnostic_pending_started_ms;
static bool flash_diagnostic_last_ds_paused;
static TlEraseOnlyDiagnosticGate erase_only_diagnostic_gate;
static uint32_t erase_only_pending_started_ms;
static TlConfigFillDiagnosticGate config_fill_diagnostic_gate;
static uint32_t config_fill_pending_started_ms;
static uint32_t config_fill_next_allowed_ms;
static uint32_t config_fill_started_us;
static TlChannelConfiguration config_fill_configuration[TL_LOGICAL_CHANNEL_COUNT];
static TlPreflightDiagnosticGate preflight_diagnostic_gate;
static uint32_t preflight_pending_started_ms;
static bool preflight_conflict_blocks_flash;
#endif

enum {
    TL_FLASH_DIAG_PREPARE_TIMEOUT_MS = 3000U,
    TL_FLASH_PREFLIGHT_ACK_QUARANTINE_MS = 500U,
    /* A complete normal DS18B20 sample period is left between diagnostic
       appends; the fill never monopolises the main loop. */
    TL_CONFIG_FILL_INTER_APPEND_MS = TL_DS18B20_DEFAULT_SAMPLE_PERIOD_MS
};

static void tl_app_resume_after_persistence(uint32_t now_ms) {
#if TL_ENABLE_FLASH_DIAGNOSTICS
    uint32_t started_us = tl_microseconds_now();
#endif
    tl_ds18b20_resume_after_persistence(&ds18b20_service, now_ms);
    tl_nextion_stm32_resume_after_persistence(now_ms);
#if TL_ENABLE_FLASH_DIAGNOSTICS
    if (tl_diag_normal_commit_timing.active) {
        tl_diag_normal_commit_timing.resume_us =
            tl_microseconds_elapsed(started_us, tl_microseconds_now());
    }
#endif
}

#if TL_ENABLE_FLASH_DIAGNOSTICS
static uint32_t tl_app_timing_now(void *context) {
    (void)context;
    return tl_microseconds_now();
}

static void tl_app_normal_timing_start(void) {
    memset((void *)&tl_diag_normal_commit_timing, 0, sizeof(tl_diag_normal_commit_timing));
    tl_diag_normal_commit_timing.request_started_us = tl_microseconds_now();
    tl_diag_normal_commit_timing.active = true;
}

static void tl_app_normal_timing_reply_queued(void) {
    if (tl_diag_normal_commit_timing.active) {
        tl_diag_normal_commit_timing.response_queued_us = tl_microseconds_elapsed(
            tl_diag_normal_commit_timing.request_started_us, tl_microseconds_now());
        tl_diag_normal_commit_timing.active = false;
    }
}
#endif

static TlChannelPersistStatus tl_app_persist_configuration(void *context,
    const TlChannelConfiguration configuration[TL_LOGICAL_CHANNEL_COUNT]) {
    TlConfigJournalStatus status;
    (void)context;
    /* This callback runs only from tl_app_poll(), never from USART1 IRQ.
       The controlled pause prevents a new Convert T.  Authorization stays
       default-deny until the separately approved hardware procedure. */
    if (!flash_diagnostic_commit_armed && !normal_commit_armed) {
        /* The normal service records the valid COMMIT as pending first.  The
           main loop, rather than USART1 event handling, will later arm this
           callback after both peripherals have reached a safe state. */
        return TL_CHANNEL_PERSIST_PENDING;
    }
    if (
        !tl_ds18b20_is_persistence_paused(&ds18b20_service) ||
        !tl_nextion_stm32_can_persist()) {
        ++config_save_deferred_cycles;
        return TL_CHANNEL_PERSIST_FAILED;
    }
    if (!tl_flash_stm32_authorize_writes(&config_flash, true)) {
        tl_app_resume_after_persistence(HAL_GetTick());
        return TL_CHANNEL_PERSIST_FAILED;
    }
    {
        uint32_t started_us = tl_microseconds_now();
        uint32_t program_before = config_flash.total_program_us;
        status = tl_config_journal_save(&config_journal, configuration,
                                        &config_journal_diagnostics);
        tl_diag_flash_result.commit_elapsed_us =
            tl_microseconds_elapsed(started_us, tl_microseconds_now());
        tl_diag_flash_result.program_elapsed_us =
            config_flash.total_program_us - program_before;
        tl_diag_flash_result.erase_elapsed_us = config_flash.last_erase_us;
        tl_diag_flash_result.verify_elapsed_us = tl_diag_flash_result.commit_elapsed_us -
            tl_diag_flash_result.program_elapsed_us - tl_diag_flash_result.erase_elapsed_us;
#if TL_ENABLE_FLASH_DIAGNOSTICS
        if (tl_diag_normal_commit_timing.active) {
            tl_diag_normal_commit_timing.journal_total_us = tl_diag_flash_result.commit_elapsed_us;
            tl_diag_normal_commit_timing.erase_spare_us = config_journal_timing.erase_spare_us;
            tl_diag_normal_commit_timing.program_cfg_us = config_journal_timing.program_cfg_us;
            tl_diag_normal_commit_timing.verify_cfg_us = config_journal_timing.verify_cfg_us;
            tl_diag_normal_commit_timing.erase_old_us = config_journal_timing.erase_old_us;
            tl_diag_normal_commit_timing.rollover = config_journal_timing.rollover;
        }
#endif
    }
    tl_flash_stm32_revoke_writes(&config_flash);
    tl_app_resume_after_persistence(HAL_GetTick());
    return status == TL_CONFIG_JOURNAL_OK ? TL_CHANNEL_PERSIST_SAVED :
                                           TL_CHANNEL_PERSIST_FAILED;
}

static void tl_app_process_normal_commit(void) {
    TlBindingReply reply;
    uint32_t now_ms;
    /* A terminal result is kept until it has entered the ordinary binding
       reply queue.  This prevents a verified save from becoming invisible if
       an unrelated reply was still being transmitted when USART1 resumed. */
    if (normal_commit_reply_pending) {
        if (tl_nextion_stm32_publish_binding_reply(&normal_commit_reply)) {
            normal_commit_reply_pending = false;
        }
        return;
    }
    if (!tl_channel_service_commit_pending(&channel_service)) return;
#if TL_ENABLE_FLASH_DIAGNOSTICS
    /* A diagnostic erase owns the controlled pause.  A simultaneously pending
       normal COMMIT must not become a second Flash owner. */
    if (tl_erase_only_diagnostic_is_active(tl_diag_erase_only_result.state) ||
        tl_config_fill_diagnostic_is_active(tl_diag_config_fill_result.state)) return;
#endif
    now_ms = HAL_GetTick();
    if (normal_commit_pending_started_ms == 0U) {
        normal_commit_pending_started_ms = now_ms;
#if TL_ENABLE_FLASH_DIAGNOSTICS
        tl_app_normal_timing_start();
#endif
    }
    tl_ds18b20_request_persistence_pause(&ds18b20_service);
    tl_nextion_stm32_prepare_persistence();
#if TL_ENABLE_FLASH_DIAGNOSTICS
    if (tl_diag_normal_commit_timing.active &&
        tl_ds18b20_is_persistence_paused(&ds18b20_service) &&
        tl_diag_normal_commit_timing.prepare_ds18b20_us == 0U) {
        tl_diag_normal_commit_timing.prepare_ds18b20_us = tl_microseconds_elapsed(
            tl_diag_normal_commit_timing.request_started_us, tl_microseconds_now());
    }
    if (tl_diag_normal_commit_timing.active && tl_nextion_stm32_can_persist() &&
        tl_diag_normal_commit_timing.prepare_usart1_us == 0U) {
        tl_diag_normal_commit_timing.prepare_usart1_us = tl_microseconds_elapsed(
            tl_diag_normal_commit_timing.request_started_us, tl_microseconds_now());
    }
#endif
    if ((uint32_t)(now_ms - normal_commit_pending_started_ms) >=
        TL_FLASH_DIAG_PREPARE_TIMEOUT_MS) {
        tl_app_resume_after_persistence(now_ms);
        reply = tl_channel_service_fail_commit(&channel_service);
        normal_commit_pending_started_ms = 0U;
        normal_commit_reply = reply;
        normal_commit_reply_pending = true;
#if TL_ENABLE_FLASH_DIAGNOSTICS
        tl_app_normal_timing_reply_queued();
#endif
        return;
    }
    if (!tl_ds18b20_is_persistence_paused(&ds18b20_service) ||
        !tl_nextion_stm32_can_persist()) return;
#if TL_ENABLE_FLASH_DIAGNOSTICS
    if (tl_diag_normal_commit_timing.active)
        tl_diag_normal_commit_timing.prepare_both_us = tl_microseconds_elapsed(
            tl_diag_normal_commit_timing.request_started_us, tl_microseconds_now());
#endif
    normal_commit_armed = true;
    reply = tl_channel_service_finish_commit(&channel_service);
    normal_commit_armed = false;
    normal_commit_pending_started_ms = 0U;
    normal_commit_reply = reply;
    normal_commit_reply_pending = true;
#if TL_ENABLE_FLASH_DIAGNOSTICS
    tl_app_normal_timing_reply_queued();
#endif
}

#if TL_ENABLE_FLASH_DIAGNOSTICS
static void tl_app_copy_flash_mailbox(TlFlashDiagnosticMailbox *destination) {
    const volatile uint8_t *source = (const volatile uint8_t *)&tl_diag_flash_mailbox;
    uint8_t *target = (uint8_t *)destination;
    for (size_t i = 0U; i < sizeof(*destination); ++i) target[i] = source[i];
}

static void tl_app_copy_preflight_request(TlPreflightDiagnosticRequest *destination) {
    const volatile uint8_t *source = (const volatile uint8_t *)&tl_diag_preflight_request;
    uint8_t *target = (uint8_t *)destination;
    for (size_t i = 0U; i < sizeof(*destination); ++i) target[i] = source[i];
}

static void tl_app_copy_erase_only_request(TlEraseOnlyDiagnosticMailbox *destination) {
    const volatile uint8_t *source = (const volatile uint8_t *)&tl_diag_erase_only_mailbox;
    uint8_t *target = (uint8_t *)destination;
    for (size_t i = 0U; i < sizeof(*destination); ++i) target[i] = source[i];
}

static void tl_app_copy_config_fill_request(TlConfigFillDiagnosticMailbox *destination) {
    const volatile uint8_t *source = (const volatile uint8_t *)&tl_diag_config_fill_mailbox;
    uint8_t *target = (uint8_t *)destination;
    for (size_t i = 0U; i < sizeof(*destination); ++i) target[i] = source[i];
}

static bool tl_app_preflight_request_is_staged(const TlPreflightDiagnosticRequest *request) {
    return request->confirm_magic == 0U && request->cancel_magic == 0U;
}

static TlBindingReply tl_app_diagnostic_binding(uint16_t request_id,
    TlNextionBindingAction action, uint8_t channel,
    const TlChannelConfiguration *configuration) {
    TlNextionEvent event;
    memset(&event, 0, sizeof(event));
    event.kind = TL_NEXTION_EVENT_BINDING;
    event.request_id = request_id;
    event.binding_action = action;
    event.channel = channel;
    if (configuration != NULL) {
        event.rom = configuration->rom;
        event.value = configuration->enabled ? 1U : 0U;
        memcpy(event.name, configuration->name, sizeof(configuration->name));
    }
    return tl_channel_service_handle(&channel_service, &event);
}

static bool tl_app_flash_request_is_staged(const TlFlashDiagnosticMailbox *request) {
    return request->confirm_magic == 0U && request->cancel_magic == 0U;
}

static bool tl_app_erase_only_request_is_staged(const TlEraseOnlyDiagnosticMailbox *request) {
    return request->confirm_magic == 0U && request->cancel_magic == 0U;
}

static bool tl_app_config_fill_request_is_staged(const TlConfigFillDiagnosticMailbox *request) {
    return request->confirm_magic == 0U && request->cancel_magic == 0U;
}

static bool tl_app_configuration_equal(
    const TlChannelConfiguration left[TL_LOGICAL_CHANNEL_COUNT],
    const TlChannelConfiguration right[TL_LOGICAL_CHANNEL_COUNT]) {
    for (uint8_t i = 0U; i < TL_LOGICAL_CHANNEL_COUNT; ++i) {
        if (left[i].enabled != right[i].enabled || left[i].assigned != right[i].assigned ||
            memcmp(left[i].name, right[i].name, sizeof(left[i].name)) != 0 ||
            memcmp(left[i].rom.bytes, right[i].rom.bytes, sizeof(left[i].rom.bytes)) != 0) return false;
    }
    return true;
}

static void tl_app_end_flash_prepare(uint32_t now_ms) {
    tl_ds18b20_resume_after_persistence(&ds18b20_service, now_ms);
    tl_nextion_stm32_resume_after_persistence(now_ms);
}

static void tl_app_capture_erase_only_prepare(void) {
    TlEraseOnlyDiagnosticResult *result = (TlEraseOnlyDiagnosticResult *)&tl_diag_erase_only_result;
    uint32_t now_us = tl_microseconds_now();
    if (tl_ds18b20_is_persistence_paused(&ds18b20_service) &&
        result->prepare_ds18b20_us == 0U) {
        result->prepare_ds18b20_us = tl_microseconds_elapsed(result->request_started_us, now_us);
    }
    if (tl_nextion_stm32_can_persist() && result->prepare_usart1_us == 0U) {
        result->prepare_usart1_us = tl_microseconds_elapsed(result->request_started_us, now_us);
    }
}

static void tl_app_finish_erase_only(TlFlashDiagnosticState terminal_state,
                                     uint32_t code, uint32_t now_ms) {
    TlEraseOnlyDiagnosticResult *result = (TlEraseOnlyDiagnosticResult *)&tl_diag_erase_only_result;
    uint32_t resume_started_us = tl_microseconds_now();
    tl_flash_stm32_revoke_writes(&config_flash);
    tl_app_end_flash_prepare(now_ms);
    result->resume_us = tl_microseconds_elapsed(resume_started_us, tl_microseconds_now());
    result->total_us = tl_microseconds_elapsed(result->request_started_us, tl_microseconds_now());
    result->flash_error = config_flash.last_error;
    result->flash_locked_after = !tl_flash_stm32_writes_are_authorized(&config_flash);
    result->pvd_configured = config_flash.pvd_configured;
    result->pvdo_active = __HAL_PWR_GET_FLAG(PWR_FLAG_PVDO) != RESET;
    result->services_resumed = true;
    tl_erase_only_diagnostic_finish(&erase_only_diagnostic_gate, result, terminal_state, code);
}

static void tl_app_capture_prepare(bool terminal, uint32_t now_ms,
                                   uint32_t completion_code) {
    TlNextionPersistenceSnapshot uart;
    TlFlashDiagnosticPrepareSnapshot *snapshot =
        (TlFlashDiagnosticPrepareSnapshot *)&tl_diag_persist_prepare;
    uint32_t now_us = tl_microseconds_now();
    tl_nextion_stm32_get_persistence_snapshot(&uart, now_ms);
    ++snapshot->poll_count;
    if (snapshot->ds_prepare_us == 0U) snapshot->ds_prepare_us = now_us;
    if (snapshot->uart_prepare_us == 0U) snapshot->uart_prepare_us = now_us;
    if (tl_ds18b20_is_persistence_paused(&ds18b20_service)) {
        if (!flash_diagnostic_last_ds_paused) ++snapshot->ds_idle_transitions;
        if (!snapshot->ds_ready_seen) { snapshot->ds_ready_seen = true; snapshot->ds_ready_us = now_us; }
        flash_diagnostic_last_ds_paused = true;
    } else flash_diagnostic_last_ds_paused = false;
    if (tl_nextion_stm32_can_persist() && !snapshot->uart_ready_seen) {
        snapshot->uart_ready_seen = true; snapshot->uart_ready_us = now_us;
    }
    if (snapshot->ds_ready_seen && snapshot->uart_ready_seen && !snapshot->both_ready_seen) {
        snapshot->both_ready_seen = true; snapshot->both_ready_us = now_us;
    }
    snapshot->final_not_ready_bits = 0U;
    if (!tl_ds18b20_is_persistence_paused(&ds18b20_service)) snapshot->final_not_ready_bits |= TL_FLASH_PREPARE_DS_NOT_PAUSED;
    if (uart.tx_busy) snapshot->final_not_ready_bits |= TL_FLASH_PREPARE_UART_TX_BUSY;
    if (uart.tx_count != 0U) snapshot->final_not_ready_bits |= TL_FLASH_PREPARE_UART_TX_QUEUED;
    if (uart.waiting_ack) snapshot->final_not_ready_bits |= TL_FLASH_PREPARE_UART_ACK_WAIT;
    if (uart.binding_reply_pending) snapshot->final_not_ready_bits |= TL_FLASH_PREPARE_UART_BINDING;
    if (uart.snapshot_active) snapshot->final_not_ready_bits |= TL_FLASH_PREPARE_UART_SNAPSHOT;
    if (uart.refresh_active) snapshot->final_not_ready_bits |= TL_FLASH_PREPARE_UART_REFRESH;
    if (uart.ack_quarantined) snapshot->final_not_ready_bits |= TL_FLASH_PREPARE_UART_ACK_QUARANTINE;
    snapshot->final_ds_state = (uint8_t)ds18b20_service.state;
    snapshot->final_tx_count = uart.tx_count;
    snapshot->final_tx_busy = uart.tx_busy;
    snapshot->final_waiting_ack = uart.waiting_ack;
    snapshot->final_snapshot_active = uart.snapshot_active;
    snapshot->final_refresh_active = uart.refresh_active;
    snapshot->final_ack_quarantined = uart.ack_quarantined;
    snapshot->final_uart_persistence_state = uart.persistence_state;
    snapshot->tx_commands_after_prepare = uart.tx_commands_after_prepare;
    snapshot->ack_timeouts = tl_nextion_diagnostics.tx_errors;
    snapshot->periodic_commands_dropped = uart.periodic_commands_dropped;
    snapshot->snapshot_commands_dropped = uart.snapshot_commands_dropped;
    snapshot->periodic_acks_cancelled = uart.periodic_acks_cancelled;
    snapshot->mandatory_messages_blocking = uart.mandatory_messages_blocking;
    snapshot->tx_last_complete_ms = uart.tx_last_complete_ms;
    snapshot->quiescent_ms = uart.quiescent_ms;
    if (terminal) {
        snapshot->pending_exited_us = now_us;
        snapshot->pending_wait_ms = (uint32_t)(now_ms - flash_diagnostic_pending_started_ms);
        snapshot->completion_code = completion_code;
    }
}

static void tl_app_capture_preflight(bool terminal, uint32_t now_ms,
                                     uint32_t completion_code) {
    TlNextionPersistenceSnapshot uart;
    TlPreflightDiagnosticSnapshot *snapshot =
        (TlPreflightDiagnosticSnapshot *)&tl_diag_preflight_snapshot;
    uint32_t now_us = tl_microseconds_now();
    tl_nextion_stm32_get_persistence_snapshot(&uart, now_ms);
    ++snapshot->poll_count;
    if (tl_ds18b20_is_persistence_paused(&ds18b20_service) && !snapshot->ds_ready_seen) {
        snapshot->ds_ready_seen = true;
        snapshot->ds_ready_us = now_us;
    }
    if (tl_nextion_stm32_can_persist() && !snapshot->uart_ready_seen) {
        snapshot->uart_ready_seen = true;
        snapshot->uart_ready_us = now_us;
    }
    if (snapshot->ds_ready_seen && snapshot->uart_ready_seen && !snapshot->both_ready_seen) {
        snapshot->both_ready_seen = true;
        snapshot->both_ready_us = now_us;
    }
    snapshot->final_not_ready_bits = 0U;
    if (!tl_ds18b20_is_persistence_paused(&ds18b20_service)) snapshot->final_not_ready_bits |= TL_FLASH_PREPARE_DS_NOT_PAUSED;
    if (uart.tx_busy) snapshot->final_not_ready_bits |= TL_FLASH_PREPARE_UART_TX_BUSY;
    if (uart.tx_count != 0U) snapshot->final_not_ready_bits |= TL_FLASH_PREPARE_UART_TX_QUEUED;
    if (uart.waiting_ack) snapshot->final_not_ready_bits |= TL_FLASH_PREPARE_UART_ACK_WAIT;
    if (uart.binding_reply_pending) snapshot->final_not_ready_bits |= TL_FLASH_PREPARE_UART_BINDING;
    if (uart.snapshot_active) snapshot->final_not_ready_bits |= TL_FLASH_PREPARE_UART_SNAPSHOT;
    if (uart.refresh_active) snapshot->final_not_ready_bits |= TL_FLASH_PREPARE_UART_REFRESH;
    if (uart.ack_quarantined) snapshot->final_not_ready_bits |= TL_FLASH_PREPARE_UART_ACK_QUARANTINE;
    snapshot->final_ds_state = (uint8_t)ds18b20_service.state;
    snapshot->final_tx_count = uart.tx_count;
    snapshot->final_tx_busy = uart.tx_busy;
    snapshot->final_waiting_ack = uart.waiting_ack;
    snapshot->final_ack_quarantined = uart.ack_quarantined;
    snapshot->final_uart_persistence_state = uart.persistence_state;
    snapshot->periodic_commands_dropped = uart.periodic_commands_dropped;
    snapshot->periodic_acks_cancelled = uart.periodic_acks_cancelled;
    snapshot->mandatory_messages_blocking = uart.mandatory_messages_blocking;
    snapshot->tx_last_complete_ms = uart.tx_last_complete_ms;
    snapshot->quiescent_ms = uart.quiescent_ms;
    snapshot->ack_quarantine_duration_ms = uart.periodic_acks_cancelled != 0U ?
        TL_FLASH_PREFLIGHT_ACK_QUARANTINE_MS : 0U;
    if (terminal) {
        snapshot->pending_exited_us = now_us;
        snapshot->pending_wait_ms = (uint32_t)(now_ms - preflight_pending_started_ms);
        snapshot->completion_code = completion_code;
    }
}

static bool tl_app_preflight_pending(void) {
    return tl_diag_preflight_result.state == TL_PREFLIGHT_DIAG_PENDING;
}

static void tl_app_finish_preflight(TlPreflightDiagnosticState state,
                                    uint32_t code, uint32_t now_ms) {
    tl_app_capture_preflight(true, now_ms, code);
    tl_app_end_flash_prepare(now_ms);
    tl_preflight_diagnostic_finish(&preflight_diagnostic_gate,
                                   (TlPreflightDiagnosticResult *)&tl_diag_preflight_result,
                                   state, code);
    tl_diag_preflight_snapshot.services_resumed = true;
}

/* A simultaneous diagnostic owner is a terminal safety fault for this boot.
 * If a real COMMIT had already reached PENDING, it may have paused both
 * services; release them and clear its non-consuming pending gate before
 * latching the conflict.  No journal/Flash call is possible afterwards. */
static void tl_app_reject_diagnostic_conflict(uint16_t preflight_request_id,
                                              uint32_t now_ms) {
    if (tl_diag_flash_result.state == TL_FLASH_DIAG_PENDING) {
        tl_flash_diagnostic_cancel_pending(&flash_diagnostic_gate,
                                           tl_diag_flash_result.request_id,
                                           (TlFlashDiagnosticResult *)&tl_diag_flash_result);
    }
    flash_diagnostic_commit_armed = false;
    tl_app_end_flash_prepare(now_ms);
    preflight_conflict_blocks_flash = true;
    if (preflight_diagnostic_gate.pending) {
        tl_preflight_diagnostic_finish(&preflight_diagnostic_gate,
            (TlPreflightDiagnosticResult *)&tl_diag_preflight_result,
            TL_PREFLIGHT_DIAG_REJECTED, TL_FLASH_DIAG_RESULT_INVALID_REQUEST);
    } else {
        tl_diag_preflight_result.state = TL_PREFLIGHT_DIAG_REJECTED;
        tl_diag_preflight_result.result = TL_FLASH_DIAG_RESULT_INVALID_REQUEST;
        tl_diag_preflight_result.request_id = preflight_request_id;
        tl_diag_preflight_result.services_resumed = true;
    }
    tl_diag_preflight_snapshot.services_resumed = true;
}

static void tl_app_process_erase_only_diagnostic(void) {
    TlEraseOnlyDiagnosticMailbox request;
    TlFlashDiagnosticMailbox flash_request;
    TlEraseOnlyDiagnosticResult *result = (TlEraseOnlyDiagnosticResult *)&tl_diag_erase_only_result;
    uint32_t now_ms = HAL_GetTick();
    tl_app_copy_erase_only_request(&request);
    if (result->state == TL_FLASH_DIAG_IDLE) {
        if ((request.arm_magic == 0U && request.confirm_magic == 0U &&
             request.cancel_magic == 0U) || tl_app_erase_only_request_is_staged(&request)) return;
        if (request.cancel_magic == TL_ERASE_ONLY_DIAG_CANCEL_MAGIC) {
            result->state = TL_FLASH_DIAG_CANCELLED;
            result->request_id = request.request_id;
            result->services_resumed = true;
            result->flash_locked_after = !tl_flash_stm32_writes_are_authorized(&config_flash);
            return;
        }
        tl_app_copy_flash_mailbox(&flash_request);
        if (tl_app_preflight_pending() || tl_channel_service_commit_pending(&channel_service) ||
            tl_config_fill_diagnostic_is_active(tl_diag_config_fill_result.state) ||
            tl_flash_diagnostic_is_active(tl_diag_flash_result.state) ||
            tl_flash_diagnostic_request_claims_commit(&flash_request,
                                                      tl_diag_flash_result.state) ||
            !tl_erase_only_diagnostic_start_pending(&erase_only_diagnostic_gate, &request, true,
                                                    result)) {
            if (result->state == TL_FLASH_DIAG_IDLE) {
                result->state = TL_FLASH_DIAG_REJECTED;
                result->result = TL_FLASH_DIAG_RESULT_CONFLICT;
                result->request_id = request.request_id;
            }
            result->flash_locked_after = !tl_flash_stm32_writes_are_authorized(&config_flash);
            return;
        }
        erase_only_pending_started_ms = now_ms;
        result->request_started_us = tl_microseconds_now();
        result->pvd_configured = config_flash.pvd_configured;
        result->pvdo_active = __HAL_PWR_GET_FLAG(PWR_FLAG_PVDO) != RESET;
        return;
    }
    if (result->state != TL_FLASH_DIAG_PENDING) return;
    if (request.cancel_magic == TL_ERASE_ONLY_DIAG_CANCEL_MAGIC) {
        tl_erase_only_diagnostic_cancel_pending(&erase_only_diagnostic_gate, request.request_id, result);
        tl_app_finish_erase_only(TL_FLASH_DIAG_CANCELLED, TL_FLASH_DIAG_RESULT_NONE, now_ms);
        return;
    }
    tl_app_copy_flash_mailbox(&flash_request);
    if (request.request_id != result->request_id ||
        request.arm_magic != TL_ERASE_ONLY_DIAG_ARM_MAGIC ||
        request.confirm_magic != TL_ERASE_ONLY_DIAG_CONFIRM_MAGIC ||
        tl_app_preflight_pending() || tl_channel_service_commit_pending(&channel_service) ||
        tl_config_fill_diagnostic_is_active(tl_diag_config_fill_result.state) ||
        tl_flash_diagnostic_is_active(tl_diag_flash_result.state) ||
        tl_flash_diagnostic_request_claims_commit(&flash_request, tl_diag_flash_result.state)) {
        tl_app_finish_erase_only(TL_FLASH_DIAG_REJECTED, TL_FLASH_DIAG_RESULT_CONFLICT, now_ms);
        return;
    }
    tl_ds18b20_request_persistence_pause(&ds18b20_service);
    tl_nextion_stm32_prepare_persistence();
    tl_app_capture_erase_only_prepare();
    if ((uint32_t)(now_ms - erase_only_pending_started_ms) >= TL_FLASH_DIAG_PREPARE_TIMEOUT_MS) {
        tl_erase_only_diagnostic_timeout_pending(&erase_only_diagnostic_gate, request.request_id, result);
        tl_app_finish_erase_only(TL_FLASH_DIAG_FAILED, TL_FLASH_DIAG_RESULT_WAIT_TIMEOUT, now_ms);
        return;
    }
    if (!tl_ds18b20_is_persistence_paused(&ds18b20_service) ||
        !tl_nextion_stm32_can_persist()) return;
    if (!tl_erase_only_diagnostic_begin_execute(&erase_only_diagnostic_gate,
                                                request.request_id, result)) {
        tl_app_finish_erase_only(TL_FLASH_DIAG_REJECTED, TL_FLASH_DIAG_RESULT_INVALID_REQUEST, now_ms);
        return;
    }
    if (!tl_flash_stm32_authorize_writes(&config_flash, true)) {
        tl_app_finish_erase_only(TL_FLASH_DIAG_FAILED, TL_FLASH_DIAG_RESULT_FLASH_DENIED, HAL_GetTick());
        return;
    }
    {
        uint32_t erase_started_us = tl_microseconds_now();
        bool erased = tl_flash_stm32_erase_sector7_only(&config_flash);
        result->erase_sector7_us = tl_microseconds_elapsed(erase_started_us, tl_microseconds_now());
        tl_app_finish_erase_only(erased ? TL_FLASH_DIAG_SUCCESS : TL_FLASH_DIAG_FAILED,
                                 erased ? TL_FLASH_DIAG_RESULT_NONE : TL_FLASH_DIAG_RESULT_ERASE_FAILED,
                                 HAL_GetTick());
    }
}

static void tl_app_finish_config_fill(TlFlashDiagnosticState terminal_state,
                                      uint32_t code, uint32_t now_ms) {
    TlConfigFillDiagnosticResult *result =
        (TlConfigFillDiagnosticResult *)&tl_diag_config_fill_result;
    tl_flash_stm32_revoke_writes(&config_flash);
    tl_app_end_flash_prepare(now_ms);
    result->elapsed_us = tl_microseconds_elapsed(config_fill_started_us, tl_microseconds_now());
    result->last_error = config_flash.last_error;
    result->flash_locked_after = !tl_flash_stm32_writes_are_authorized(&config_flash);
    result->pvd_configured = config_flash.pvd_configured;
    result->pvdo_active = __HAL_PWR_GET_FLAG(PWR_FLAG_PVDO) != RESET;
    tl_config_fill_diagnostic_finish(&config_fill_diagnostic_gate, result, terminal_state, code);
}

static void tl_app_process_config_fill_diagnostic(void) {
    TlConfigFillDiagnosticMailbox request;
    TlConfigFillDiagnosticResult *result =
        (TlConfigFillDiagnosticResult *)&tl_diag_config_fill_result;
    TlConfigJournalDiagnostics diagnostics;
    TlConfigJournalStatus status;
    uint32_t now_ms = HAL_GetTick();

    tl_app_copy_config_fill_request(&request);
    if (result->state == TL_FLASH_DIAG_IDLE) {
        if ((request.arm_magic == 0U && request.confirm_magic == 0U &&
             request.cancel_magic == 0U) || tl_app_config_fill_request_is_staged(&request)) return;
        if (request.cancel_magic == TL_FILL_DIAG_CANCEL_MAGIC) {
            result->state = TL_FLASH_DIAG_CANCELLED;
            result->request_id = request.request_id;
            result->flash_locked_after = !tl_flash_stm32_writes_are_authorized(&config_flash);
            return;
        }
        if (tl_app_preflight_pending() || tl_channel_service_commit_pending(&channel_service) ||
            tl_erase_only_diagnostic_is_active(tl_diag_erase_only_result.state) ||
            tl_flash_diagnostic_is_active(tl_diag_flash_result.state) ||
            !tl_config_fill_diagnostic_start(&config_fill_diagnostic_gate, &request, true, result)) {
            if (result->state == TL_FLASH_DIAG_IDLE) {
                result->state = TL_FLASH_DIAG_REJECTED;
                result->result = TL_FLASH_DIAG_RESULT_CONFLICT;
                result->request_id = request.request_id;
            }
            result->flash_locked_after = !tl_flash_stm32_writes_are_authorized(&config_flash);
            return;
        }
        status = tl_config_journal_load(&config_journal, config_fill_configuration, &diagnostics);
        if (status != TL_CONFIG_JOURNAL_OK || diagnostics.active_sector != 0U ||
            diagnostics.next_slot == 0U ||
            diagnostics.next_slot >= TL_CONFIG_JOURNAL_RECORD_CAPACITY ||
            !tl_app_configuration_equal(config_fill_configuration, channel_model.committed)) {
            result->initial_slot = diagnostics.next_slot;
            result->current_slot = diagnostics.next_slot;
            result->target_slot = TL_CONFIG_JOURNAL_RECORD_CAPACITY;
            result->last_generation = diagnostics.generation;
            result->last_error = (uint32_t)status;
            tl_config_fill_diagnostic_finish(&config_fill_diagnostic_gate, result,
                                             TL_FLASH_DIAG_REJECTED,
                                             TL_FLASH_DIAG_RESULT_INVALID_REQUEST);
            return;
        }
        result->initial_slot = diagnostics.next_slot;
        result->current_slot = diagnostics.next_slot;
        result->target_slot = TL_CONFIG_JOURNAL_RECORD_CAPACITY;
        result->last_generation = diagnostics.generation;
        config_fill_pending_started_ms = now_ms;
        config_fill_next_allowed_ms = now_ms;
        config_fill_started_us = tl_microseconds_now();
        return;
    }
    if (!tl_config_fill_diagnostic_is_active(result->state)) return;
    if (request.cancel_magic == TL_FILL_DIAG_CANCEL_MAGIC) {
        tl_app_finish_config_fill(TL_FLASH_DIAG_CANCELLED, TL_FLASH_DIAG_RESULT_NONE, now_ms);
        return;
    }
    if (!tl_config_fill_diagnostic_matches(&config_fill_diagnostic_gate, &request,
                                           result->request_id) ||
        tl_app_preflight_pending() || tl_channel_service_commit_pending(&channel_service) ||
        tl_erase_only_diagnostic_is_active(tl_diag_erase_only_result.state) ||
        tl_flash_diagnostic_is_active(tl_diag_flash_result.state)) {
        tl_app_finish_config_fill(TL_FLASH_DIAG_REJECTED, TL_FLASH_DIAG_RESULT_CONFLICT, now_ms);
        return;
    }
    if (result->state == TL_FLASH_DIAG_PENDING &&
        (uint32_t)(now_ms - config_fill_next_allowed_ms) >= 0x80000000U) return;
    tl_ds18b20_request_persistence_pause(&ds18b20_service);
    tl_nextion_stm32_prepare_persistence();
    if ((uint32_t)(now_ms - config_fill_pending_started_ms) >= TL_FLASH_DIAG_PREPARE_TIMEOUT_MS) {
        tl_app_finish_config_fill(TL_FLASH_DIAG_FAILED, TL_FLASH_DIAG_RESULT_WAIT_TIMEOUT, now_ms);
        return;
    }
    if (!tl_ds18b20_is_persistence_paused(&ds18b20_service) || !tl_nextion_stm32_can_persist()) return;
    result->state = TL_FLASH_DIAG_EXECUTING;
    if (!tl_flash_stm32_authorize_writes(&config_flash, true)) {
        tl_app_finish_config_fill(TL_FLASH_DIAG_FAILED, TL_FLASH_DIAG_RESULT_FLASH_DENIED, now_ms);
        return;
    }
    status = tl_config_journal_diagnostic_append_sector6(&config_journal,
                                                           config_fill_configuration, &diagnostics);
    tl_flash_stm32_revoke_writes(&config_flash);
    tl_app_end_flash_prepare(now_ms);
    result->elapsed_us = tl_microseconds_elapsed(config_fill_started_us, tl_microseconds_now());
    result->last_error = status == TL_CONFIG_JOURNAL_OK ? config_flash.last_error : (uint32_t)status;
    result->flash_locked_after = !tl_flash_stm32_writes_are_authorized(&config_flash);
    result->pvd_configured = config_flash.pvd_configured;
    result->pvdo_active = __HAL_PWR_GET_FLAG(PWR_FLAG_PVDO) != RESET;
    result->current_slot = diagnostics.next_slot;
    result->last_generation = diagnostics.generation;
    if (status != TL_CONFIG_JOURNAL_OK || diagnostics.active_sector != 0U ||
        diagnostics.next_slot > TL_CONFIG_JOURNAL_RECORD_CAPACITY ||
        !tl_app_configuration_equal(config_fill_configuration, channel_model.committed)) {
        tl_config_fill_diagnostic_finish(&config_fill_diagnostic_gate, result,
                                         TL_FLASH_DIAG_FAILED, (uint32_t)status);
        return;
    }
    ++result->completed_writes;
    if (diagnostics.next_slot == TL_CONFIG_JOURNAL_RECORD_CAPACITY) {
        tl_config_fill_diagnostic_finish(&config_fill_diagnostic_gate, result,
                                         TL_FLASH_DIAG_SUCCESS, TL_FLASH_DIAG_RESULT_NONE);
        return;
    }
    result->state = TL_FLASH_DIAG_PENDING;
    config_fill_pending_started_ms = now_ms;
    config_fill_next_allowed_ms = now_ms + TL_CONFIG_FILL_INTER_APPEND_MS;
}

static void tl_app_process_preflight_diagnostic(void) {
    TlPreflightDiagnosticRequest request;
    TlFlashDiagnosticMailbox flash_request;
    uint32_t now_ms = HAL_GetTick();
    tl_app_copy_preflight_request(&request);
    if (tl_diag_preflight_result.state != TL_PREFLIGHT_DIAG_PENDING) {
        if (tl_diag_preflight_result.state != TL_PREFLIGHT_DIAG_IDLE &&
            request.request_id == tl_diag_preflight_result.request_id) return;
        if ((request.arm_magic == 0U && request.confirm_magic == 0U &&
             request.cancel_magic == 0U) || tl_app_preflight_request_is_staged(&request)) return;
        if (request.cancel_magic == TL_PREFLIGHT_DIAG_CANCEL_MAGIC) {
            tl_diag_preflight_result.state = TL_PREFLIGHT_DIAG_CANCELLED;
            tl_diag_preflight_result.request_id = request.request_id;
            tl_diag_preflight_result.services_resumed = true;
            return;
        }
        tl_app_copy_flash_mailbox(&flash_request);
        if (tl_erase_only_diagnostic_is_active(tl_diag_erase_only_result.state) ||
            tl_config_fill_diagnostic_is_active(tl_diag_config_fill_result.state) ||
            tl_flash_diagnostic_is_active(tl_diag_flash_result.state) ||
            tl_flash_diagnostic_request_claims_commit(&flash_request,
                                                      tl_diag_flash_result.state)) {
            tl_app_reject_diagnostic_conflict(request.request_id, now_ms);
            return;
        }
        if (!tl_preflight_diagnostic_start(&preflight_diagnostic_gate, &request, true,
                                            (TlPreflightDiagnosticResult *)&tl_diag_preflight_result)) return;
        preflight_pending_started_ms = now_ms;
        memset((void *)&tl_diag_preflight_snapshot, 0, sizeof(tl_diag_preflight_snapshot));
        tl_diag_preflight_snapshot.request_id = request.request_id;
        tl_diag_preflight_snapshot.pending_started_us = tl_microseconds_now();
        return;
    }
    if (request.cancel_magic == TL_PREFLIGHT_DIAG_CANCEL_MAGIC) {
        tl_app_finish_preflight(TL_PREFLIGHT_DIAG_CANCELLED, TL_FLASH_DIAG_RESULT_NONE, now_ms);
        return;
    }
    tl_app_copy_flash_mailbox(&flash_request);
    if (tl_erase_only_diagnostic_is_active(tl_diag_erase_only_result.state) ||
        tl_config_fill_diagnostic_is_active(tl_diag_config_fill_result.state) ||
        tl_flash_diagnostic_is_active(tl_diag_flash_result.state) ||
        tl_flash_diagnostic_request_claims_commit(&flash_request,
                                                  tl_diag_flash_result.state) ||
        request.request_id != tl_diag_preflight_result.request_id ||
        request.arm_magic != TL_PREFLIGHT_DIAG_ARM_MAGIC ||
        request.confirm_magic != TL_PREFLIGHT_DIAG_CONFIRM_MAGIC) {
        tl_app_capture_preflight(true, now_ms, TL_FLASH_DIAG_RESULT_INVALID_REQUEST);
        tl_app_reject_diagnostic_conflict(request.request_id, now_ms);
        return;
    }
    tl_ds18b20_request_persistence_pause(&ds18b20_service);
    tl_nextion_stm32_prepare_persistence();
    tl_app_capture_preflight(false, now_ms, TL_FLASH_DIAG_RESULT_NONE);
    if ((uint32_t)(now_ms - preflight_pending_started_ms) >=
        TL_FLASH_DIAG_PREPARE_TIMEOUT_MS) {
        tl_app_finish_preflight(TL_PREFLIGHT_DIAG_TIMEOUT,
                                TL_FLASH_DIAG_RESULT_WAIT_TIMEOUT, now_ms);
        return;
    }
    if (tl_ds18b20_is_persistence_paused(&ds18b20_service) &&
        tl_nextion_stm32_can_persist()) {
        tl_app_finish_preflight(TL_PREFLIGHT_DIAG_READY, TL_FLASH_DIAG_RESULT_NONE, now_ms);
    }
}

static void tl_app_run_flash_diagnostic_commit(const TlFlashDiagnosticMailbox *request,
                                               const TlChannelConfiguration *configuration,
                                               uint8_t channel_index) {
    TlBindingReply reply;
    flash_diagnostic_commit_armed = false;
    reply = tl_app_diagnostic_binding(request->request_id, TL_NEXTION_BIND_BEGIN, 0U, NULL);
    if (reply.code == TL_BIND_REPLY_OK)
        reply = tl_app_diagnostic_binding((uint16_t)(request->request_id + 1U),
                                          TL_NEXTION_BIND_REPLACE,
                                          (uint8_t)(channel_index + 1U), configuration);
    if (reply.code == TL_BIND_REPLY_DRAFT)
        reply = tl_app_diagnostic_binding((uint16_t)(request->request_id + 2U),
                                          TL_NEXTION_BIND_NAME,
                                          (uint8_t)(channel_index + 1U), configuration);
    if (reply.code == TL_BIND_REPLY_DRAFT)
        reply = tl_app_diagnostic_binding((uint16_t)(request->request_id + 3U),
                                          TL_NEXTION_BIND_ENABLE,
                                          (uint8_t)(channel_index + 1U), configuration);
    flash_diagnostic_commit_armed = reply.code == TL_BIND_REPLY_DRAFT;
    if (flash_diagnostic_commit_armed)
        reply = tl_app_diagnostic_binding((uint16_t)(request->request_id + 4U),
                                          TL_NEXTION_BIND_COMMIT, 0U, NULL);
    flash_diagnostic_commit_armed = false;
    tl_flash_diagnostic_finish(&flash_diagnostic_gate,
        (TlFlashDiagnosticResult *)&tl_diag_flash_result,
        reply.code == TL_BIND_REPLY_COMMITTED, (uint32_t)reply.code);
}

static void tl_app_process_flash_diagnostic(void) {
    TlFlashDiagnosticMailbox request;
    TlChannelConfiguration configuration;
    uint8_t channel_index;
    uint32_t now_ms = HAL_GetTick();
    if (tl_app_preflight_pending() || preflight_conflict_blocks_flash ||
        tl_erase_only_diagnostic_is_active(tl_diag_erase_only_result.state) ||
        tl_config_fill_diagnostic_is_active(tl_diag_config_fill_result.state)) return;
    if (tl_diag_flash_result.state == TL_FLASH_DIAG_EXECUTING ||
        tl_diag_flash_result.state == TL_FLASH_DIAG_SUCCESS ||
        tl_diag_flash_result.state == TL_FLASH_DIAG_FAILED ||
        tl_diag_flash_result.state == TL_FLASH_DIAG_CANCELLED ||
        tl_diag_flash_result.state == TL_FLASH_DIAG_REJECTED) return;
    tl_app_copy_flash_mailbox(&request);
    if (tl_diag_flash_result.state == TL_FLASH_DIAG_IDLE) {
        /* All-zero and partially staged mailbox fields are harmless.  GDB
           may fill payload and arm magic before confirm magic is written. */
        if ((request.arm_magic == 0U && request.confirm_magic == 0U &&
             request.cancel_magic == 0U) || tl_app_flash_request_is_staged(&request)) return;
        if (request.cancel_magic == TL_FLASH_DIAG_CANCEL_MAGIC) {
            tl_diag_flash_result.state = TL_FLASH_DIAG_CANCELLED;
            tl_diag_flash_result.request_id = request.request_id;
            return;
        }
        if (!tl_flash_diagnostic_start_pending(&flash_diagnostic_gate, &request, true,
                                               &configuration, &channel_index,
                                               (TlFlashDiagnosticResult *)&tl_diag_flash_result)) return;
        flash_diagnostic_pending_started_ms = now_ms;
        memset((void *)&tl_diag_persist_prepare, 0, sizeof(tl_diag_persist_prepare));
        tl_diag_persist_prepare.request_id = request.request_id;
        tl_diag_persist_prepare.pending_started_us = tl_microseconds_now();
        flash_diagnostic_last_ds_paused = false;
        return;
    }
    /* PENDING does not consume the one permitted COMMIT.  First keep 1-Wire
       from starting another cycle, then drain/cancel display traffic. */
    if (request.cancel_magic == TL_FLASH_DIAG_CANCEL_MAGIC) {
        tl_flash_diagnostic_cancel_pending(&flash_diagnostic_gate, request.request_id,
                                           (TlFlashDiagnosticResult *)&tl_diag_flash_result);
        tl_app_end_flash_prepare(now_ms);
        return;
    }
    if (!tl_flash_diagnostic_validate(&request, &configuration, &channel_index) ||
        request.request_id != tl_diag_flash_result.request_id) {
        tl_diag_flash_result.state = TL_FLASH_DIAG_REJECTED;
        tl_diag_flash_result.result = TL_FLASH_DIAG_RESULT_INVALID_REQUEST;
        tl_app_end_flash_prepare(now_ms);
        return;
    }
    tl_ds18b20_request_persistence_pause(&ds18b20_service);
    tl_nextion_stm32_prepare_persistence();
    tl_app_capture_prepare(false, now_ms, TL_FLASH_DIAG_RESULT_NONE);
    if ((uint32_t)(now_ms - flash_diagnostic_pending_started_ms) >=
        TL_FLASH_DIAG_PREPARE_TIMEOUT_MS) {
        tl_app_capture_prepare(true, now_ms, TL_FLASH_DIAG_RESULT_WAIT_TIMEOUT);
        tl_flash_diagnostic_timeout_pending(&flash_diagnostic_gate, request.request_id,
                                            (TlFlashDiagnosticResult *)&tl_diag_flash_result);
        tl_app_end_flash_prepare(now_ms);
        return;
    }
    if (!tl_ds18b20_is_persistence_paused(&ds18b20_service) ||
        !tl_nextion_stm32_can_persist()) return;
    if (!tl_flash_diagnostic_begin_execute(&flash_diagnostic_gate, request.request_id,
                                           (TlFlashDiagnosticResult *)&tl_diag_flash_result)) {
        tl_app_end_flash_prepare(now_ms);
        return;
    }
    tl_app_run_flash_diagnostic_commit(&request, &configuration, channel_index);
    tl_app_end_flash_prepare(HAL_GetTick());
}
#else
static void tl_app_process_flash_diagnostic(void) { }
#endif

static void tl_app_set_poll_led(void *context, bool on) {
    (void)context;
#if TL_ENABLE_NUCLEO_LD2
    HAL_GPIO_WritePin(USER_LED_GPIO_Port, USER_LED_Pin,
                      on ? GPIO_PIN_SET : GPIO_PIN_RESET);
#else
    (void)on;
#endif
}
#endif

void tl_app_init(void) {
#ifdef TL_TARGET_STM32
    TlOneWireBus bus = tl_onewire_stm32_bus();
    /* Identity failure only disables a future Galileosky sender.  It neither
       touches CFG1 nor prevents DS18B20, Nextion or the RS-485 receiver from
       starting. */
    (void)tl_device_identity_init();
    tl_poll_indicator_init(&poll_indicator, TL_ENABLE_NUCLEO_LD2 != 0,
                           tl_app_set_poll_led, NULL);
    tl_channel_model_init(&channel_model);
    tl_flash_stm32_init(&config_flash);
    (void)tl_flash_stm32_configure_power_monitor(&config_flash);
    /* Default-deny: this Stage does not permit physical erase/program. */
    tl_flash_stm32_revoke_writes(&config_flash);
    if (tl_config_journal_init(&config_journal, tl_flash_stm32_backend(&config_flash))) {
#if TL_ENABLE_FLASH_DIAGNOSTICS
        tl_config_journal_set_timing_source(&config_journal, tl_app_timing_now, NULL,
                                            &config_journal_timing);
        memset((void *)&tl_diag_normal_commit_timing, 0, sizeof(tl_diag_normal_commit_timing));
#endif
        (void)tl_config_journal_load_model(&config_journal, &channel_model,
                                           &config_journal_diagnostics);
    }
    tl_channel_service_init(&channel_service, &channel_model);
    tl_flash_diagnostic_gate_init(&flash_diagnostic_gate);
    normal_commit_armed = false;
    normal_commit_pending_started_ms = 0U;
    normal_commit_reply_pending = false;
    memset(&normal_commit_reply, 0, sizeof(normal_commit_reply));
#if TL_ENABLE_FLASH_DIAGNOSTICS
    tl_erase_only_diagnostic_gate_init(&erase_only_diagnostic_gate);
    memset((void *)&tl_diag_erase_only_mailbox, 0, sizeof(tl_diag_erase_only_mailbox));
    memset((void *)&tl_diag_erase_only_result, 0, sizeof(tl_diag_erase_only_result));
    tl_config_fill_diagnostic_gate_init(&config_fill_diagnostic_gate);
    memset((void *)&tl_diag_config_fill_mailbox, 0, sizeof(tl_diag_config_fill_mailbox));
    memset((void *)&tl_diag_config_fill_result, 0, sizeof(tl_diag_config_fill_result));
    tl_preflight_diagnostic_gate_init(&preflight_diagnostic_gate);
    preflight_conflict_blocks_flash = false;
#endif
    {
        TlChannelPersistence persistence = { NULL, tl_app_persist_configuration };
        tl_channel_service_set_persistence(&channel_service, &persistence);
    }
    (void)tl_ds18b20_init(&ds18b20_service, &bus, NULL, HAL_GetTick());
    tl_measurement_cycle_init(&measurement_cycle);
    tl_ds18b20_set_cycle_started_callback(&ds18b20_service,
                                          tl_app_measurement_cycle_started, NULL);
    tl_ds18b20_set_cycle_callbacks(&ds18b20_service,
                                   tl_app_measurement_conversion_complete,
                                   tl_app_measurement_device_read,
                                   tl_app_measurement_cycle_finished, NULL);
    /* Capture only after committed CFG1 has been restored and the DS18B20
       service exists.  No first measurement is required: channels correctly
       begin as invalid until the first successful read. */
    tl_telemetry_snapshot_store_init(&telemetry_snapshot_store);
    (void)tl_telemetry_snapshot_store_update_cycle(&telemetry_snapshot_store,
                                                    &channel_model,
                                                    &measurement_cycle, HAL_GetTick());
    tl_nextion_stm32_init(&ds18b20_service, &channel_service, &channel_model, HAL_GetTick());
    /* No frame is enqueued here: USART6 remains a passive receiver until a
       future protocol layer explicitly submits bytes. */
    tl_rs485_stm32_init(tl_microseconds_now());
#if TL_ENABLE_GALILEOSKY_TX
    tl_galileosky_delivery_init(&galileosky_delivery, tl_rs485_stm32_transport());
    memset((void *)&tl_galileosky_delivery_diag_snapshot, 0,
           sizeof(tl_galileosky_delivery_diag_snapshot));
#endif
#if !TL_ENABLE_UTC_SETUP_COMMISSIONING
    /* This experimental route is strictly observational.  In particular, it
       never calls adapter initialize/set_utc, so RC-F4 calendar and BKP
       values survive untouched and a failure cannot hold up sensor startup. */
    if (tl_rtc_stm32_make_observer_adapter(&utc_rtc_adapter)) {
        tl_utc_runtime_init(&utc_runtime, &utc_rtc_adapter,
                            tl_app_utc_monotonic_now, NULL);
    }
#endif
#if TL_ENABLE_UTC_SETUP_COMMISSIONING
    /* This adapter is created at boot but remains read-only until a complete
       UTC,ARM / UTC,SET nonce transaction reaches foreground code. */
    if (tl_rtc_stm32_make_adapter(&utc_setup_rtc_adapter)) {
        tl_utc_setup_session_init(&utc_setup_session, &utc_setup_rtc_adapter,
                                  tl_app_utc_monotonic_now, NULL,
                                  HAL_GetUIDw0() ^ HAL_GetUIDw1() ^ HAL_GetUIDw2());
        tl_utc_arm_trace_reset();
        utc_setup_last_trust = utc_setup_session.runtime.service.trust.state;
        tl_nextion_stm32_set_service_line_callback(tl_app_utc_setup_line, NULL);
    }
#endif
#if TL_ENABLE_RTC_BOOTSTRAP_COMMISSIONING
    /* The only reachable bootstrap route begins disabled and requires two
       debounced long holds.  No button state performs a hardware write. */
    if (tl_rtc_stm32_make_bootstrap_adapter(&commissioning_rtc_adapter)) {
        tl_rtc_commissioning_init(&rtc_commissioning,
                                  tl_app_execute_rtc_commissioning,
                                  &commissioning_rtc_adapter);
    }
#endif
#if TL_ENABLE_RS485_H2_TEST_MODE
    /* H2 starts passively in RX.  It can only enqueue an answer after a
       complete, CRC-checked request has been read via the public transport. */
    tl_rs485_h2_init(&rs485_h2_test, tl_rs485_stm32_transport());
#elif TL_ENABLE_RS485_TEST_MODE
    /* This image is deliberately distinct from production: exactly four
       arbitrary binary frames are queued once, with no retry or schedule. */
    for (uint16_t i = 0U; i < sizeof(rs485_test_medium); ++i)
        rs485_test_medium[i] = (uint8_t)(0xA5U ^ (uint8_t)(i * 37U));
    for (uint16_t i = 0U; i < sizeof(rs485_test_maximum); ++i)
        rs485_test_maximum[i] = (uint8_t)(0x3CU ^ (uint8_t)(i * 73U));
    {
        TlRs485Transport *rs485 = tl_rs485_stm32_transport();
        (void)tl_rs485_transport_enqueue(rs485, rs485_test_one, sizeof(rs485_test_one));
        (void)tl_rs485_transport_enqueue(rs485, rs485_test_short, sizeof(rs485_test_short));
        (void)tl_rs485_transport_enqueue(rs485, rs485_test_medium, sizeof(rs485_test_medium));
        (void)tl_rs485_transport_enqueue(rs485, rs485_test_maximum, sizeof(rs485_test_maximum));
    }
#endif
#endif
}

void tl_app_poll(void) {
#ifdef TL_TARGET_STM32
#if TL_ENABLE_FLASH_DIAGNOSTICS
    tl_app_process_erase_only_diagnostic();
    tl_app_process_config_fill_diagnostic();
    tl_app_process_preflight_diagnostic();
#endif
    tl_app_process_flash_diagnostic();
    tl_ds18b20_poll(&ds18b20_service, HAL_GetTick());
    tl_channel_refresh_measurements(&channel_model, &ds18b20_service, HAL_GetTick());
    tl_app_process_diagnostic_requests(&ds18b20_service);
    tl_poll_indicator_poll(&poll_indicator, HAL_GetTick());
    tl_nextion_stm32_poll(&ds18b20_service, HAL_GetTick());
    tl_rs485_stm32_poll(tl_microseconds_now());
#if TL_ENABLE_GALILEOSKY_TX
    tl_galileosky_delivery_poll(&galileosky_delivery, HAL_GetTick());
    {
        const TlGalileoskyDeliveryDiagnostics *diagnostics =
            tl_galileosky_delivery_diagnostics(&galileosky_delivery);
        if (diagnostics != NULL) tl_galileosky_delivery_diag_snapshot = *diagnostics;
    }
    {
        TlGalileoskyDeliveryLinkStatus link =
            tl_galileosky_delivery_link_status(&galileosky_delivery, true, HAL_GetTick());
        tl_nextion_stm32_publish_galileosky_status(&link, HAL_GetTick());
    }
#else
    {
        TlGalileoskyDeliveryLinkStatus link =
            tl_galileosky_delivery_link_status(NULL, false, HAL_GetTick());
        tl_nextion_stm32_publish_galileosky_status(&link, HAL_GetTick());
    }
#endif
#if TL_ENABLE_RS485_H2_TEST_MODE
    tl_rs485_h2_poll(&rs485_h2_test);
#endif
    tl_app_process_normal_commit();
    /* This is deliberately after all model-mutating work in this pass,
       including a completed committed configuration change.  Four captures
       per second bound fresh/stale publication latency to 250 ms without
       copying ten channels in every main-loop iteration. */
    (void)tl_telemetry_snapshot_store_update_cycle(&telemetry_snapshot_store,
                                                    &channel_model,
                                                    &measurement_cycle, HAL_GetTick());
#if !TL_ENABLE_UTC_SETUP_COMMISSIONING
    /* Runs after DS18B20, display and passive RS-485 servicing. */
    tl_utc_runtime_poll(&utc_runtime);
    tl_app_publish_utc_clock();
#endif
#if TL_ENABLE_UTC_SETUP_COMMISSIONING
    {
        TlUtcRuntimeDiagnostics diagnostics;
        tl_utc_setup_session_poll(&utc_setup_session);
        tl_utc_setup_session_get_diagnostics(&utc_setup_session, &diagnostics);
        if (diagnostics.time.trust_state != utc_setup_last_trust) {
            utc_setup_last_trust = diagnostics.time.trust_state;
            tl_nextion_stm32_publish_utc_setup(
                tl_app_utc_trust_name(utc_setup_last_trust),
                tl_app_utc_trust_status(utc_setup_last_trust), "", 0U);
        }
        tl_app_publish_utc_clock();
    }
#endif
#if TL_ENABLE_RTC_BOOTSTRAP_COMMISSIONING
    tl_rtc_commissioning_poll(&rtc_commissioning, tl_app_user_button_pressed(),
                              HAL_GetTick());
#endif
#endif
}

void tl_app_stop(void) {
#ifdef TL_TARGET_STM32
    tl_ds18b20_stop(&ds18b20_service);
    tl_poll_indicator_stop(&poll_indicator);
#endif
}

uint32_t tl_app_monotonic_ms(void) {
#ifdef TL_TARGET_STM32
    return HAL_GetTick();
#else
    return 0U;
#endif
}

const TlTelemetrySnapshot *tl_app_telemetry_snapshot(void) {
#ifdef TL_TARGET_STM32
    return tl_telemetry_snapshot_store_snapshot(&telemetry_snapshot_store);
#else
    return NULL;
#endif
}

bool tl_app_telemetry_snapshot_copy(TlTelemetrySnapshot *out_snapshot) {
#ifdef TL_TARGET_STM32
    return tl_telemetry_snapshot_store_copy(&telemetry_snapshot_store, out_snapshot);
#else
    (void)out_snapshot;
    return false;
#endif
}

bool tl_app_telemetry_measurement_copy(TlMeasurementCycleMetadata *out_metadata) {
#ifdef TL_TARGET_STM32
    return tl_telemetry_snapshot_store_measurement_copy(&telemetry_snapshot_store,
                                                        out_metadata);
#else
    (void)out_metadata;
    return false;
#endif
}

void tl_app_utc_time_diagnostics(TlUtcRuntimeDiagnostics *diagnostics) {
    if (diagnostics == NULL) return;
#if defined(TL_TARGET_STM32) && !TL_ENABLE_UTC_SETUP_COMMISSIONING
    tl_utc_runtime_get_diagnostics(&utc_runtime, diagnostics);
#elif defined(TL_TARGET_STM32) && TL_ENABLE_UTC_SETUP_COMMISSIONING
    tl_utc_setup_session_get_diagnostics(&utc_setup_session, diagnostics);
#else
    memset(diagnostics, 0, sizeof(*diagnostics));
#endif
}

void tl_app_rtc_commissioning_diagnostics(TlRtcCommissioning *diagnostics) {
    if (diagnostics == NULL) return;
#if defined(TL_TARGET_STM32) && TL_ENABLE_RTC_BOOTSTRAP_COMMISSIONING
    tl_rtc_commissioning_get_diagnostics(&rtc_commissioning, diagnostics);
#else
    tl_rtc_commissioning_get_diagnostics(NULL, diagnostics);
#endif
}
