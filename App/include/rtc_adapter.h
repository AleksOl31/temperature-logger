#ifndef TL_RTC_ADAPTER_H
#define TL_RTC_ADAPTER_H

#include "rtc_trust_core.h"

#include <stdbool.h>
#include <stdint.h>

enum {
    TL_RTC_LSE_STARTUP_TIMEOUT_MS = 5000U,
    TL_RTC_SETUP_READBACK_TOLERANCE_SECONDS = 2U,
    TL_RTC_SETUP_DIAGNOSTICS_VERSION = 1U
};

typedef enum {
    TL_RTC_CLOCK_SOURCE_NONE = 0,
    TL_RTC_CLOCK_SOURCE_LSE,
    TL_RTC_CLOCK_SOURCE_LSI,
    TL_RTC_CLOCK_SOURCE_HSE,
    TL_RTC_CLOCK_SOURCE_UNEXPECTED
} TlRtcClockSource;

typedef struct {
    TlRtcClockSource clock_source;
    bool lse_ready;
    bool rtc_enabled;
    uint32_t raw_bdcr;
} TlRtcBdcrState;

typedef struct {
    uint16_t year;
    uint8_t month;
    uint8_t day;
    uint8_t weekday;
    uint8_t hour;
    uint8_t minute;
    uint8_t second;
} TlRtcCalendar;

typedef enum {
    TL_RTC_ADAPTER_OK = 0,
    TL_RTC_ADAPTER_INVALID_ARGUMENT,
    TL_RTC_ADAPTER_BACKUP_ACCESS_FAILED,
    TL_RTC_ADAPTER_CLOCK_SOURCE_CONFLICT,
    TL_RTC_ADAPTER_LSE_NOT_READY,
    TL_RTC_ADAPTER_RTC_DISABLED,
    TL_RTC_ADAPTER_EMPTY_DOMAIN_SETUP_FAILED,
    TL_RTC_ADAPTER_CALENDAR_READ_FAILED,
    TL_RTC_ADAPTER_CALENDAR_INVALID,
    TL_RTC_ADAPTER_UTC_OUT_OF_RANGE,
    TL_RTC_ADAPTER_NOT_AUTHORIZED,
    TL_RTC_ADAPTER_CALENDAR_WRITE_FAILED,
    TL_RTC_ADAPTER_CALENDAR_VERIFY_FAILED,
    TL_RTC_ADAPTER_BACKUP_READ_FAILED,
    TL_RTC_ADAPTER_BACKUP_WRITE_FAILED,
    TL_RTC_ADAPTER_BACKUP_VERIFY_FAILED,
    TL_RTC_ADAPTER_UNSUPPORTED_TARGET,
    TL_RTC_ADAPTER_RTC_NOT_CONFIGURED,
    TL_RTC_ADAPTER_BOOTSTRAP_METADATA_NOT_EMPTY,
    TL_RTC_ADAPTER_BOOTSTRAP_CONFIGURATION_FAILED,
    TL_RTC_ADAPTER_DBP_NOT_READY,
    TL_RTC_ADAPTER_BKP1_WRITE_FAILED,
    TL_RTC_ADAPTER_BKP1_READBACK_FAILED,
    TL_RTC_ADAPTER_BKP1_READBACK_MISMATCH,
    TL_RTC_ADAPTER_BKP2_WRITE_FAILED,
    TL_RTC_ADAPTER_BKP2_READBACK_FAILED,
    TL_RTC_ADAPTER_BKP2_READBACK_MISMATCH,
    TL_RTC_ADAPTER_BKP0_INVALIDATE_WRITE_FAILED,
    TL_RTC_ADAPTER_BKP0_INVALIDATE_READBACK_FAILED,
    TL_RTC_ADAPTER_BKP0_INVALIDATE_READBACK_MISMATCH,
    TL_RTC_ADAPTER_BKP0_WRITE_FAILED,
    TL_RTC_ADAPTER_BKP0_READBACK_FAILED,
    TL_RTC_ADAPTER_BKP0_READBACK_MISMATCH
} TlRtcAdapterStatus;

typedef enum {
    TL_RTC_SETUP_STEP_NONE = 0,
    TL_RTC_SETUP_STEP_DBP_ENABLE,
    TL_RTC_SETUP_STEP_BKP0_INVALIDATE,
    TL_RTC_SETUP_STEP_CALENDAR_WRITE,
    TL_RTC_SETUP_STEP_CALENDAR_VERIFY,
    TL_RTC_SETUP_STEP_BKP1_WRITE,
    TL_RTC_SETUP_STEP_BKP1_READBACK,
    TL_RTC_SETUP_STEP_BKP2_WRITE,
    TL_RTC_SETUP_STEP_BKP2_READBACK,
    TL_RTC_SETUP_STEP_BKP0_COMMIT_WRITE,
    TL_RTC_SETUP_STEP_BKP0_COMMIT_READBACK,
    TL_RTC_SETUP_STEP_TRUST_VERIFYING
} TlRtcSetupStep;

/* Raw backend observations from the last enable-backup-access operation. */
typedef struct {
    uint32_t pwr_clock_enabled;
    uint32_t dbp_before;
    uint32_t enable_called;
    uint32_t dbp_after;
    uint32_t ready;
} TlRtcBackupAccessDiagnostics;

/* Last explicitly authorised SET attempt; volatile publication is done by app.c. */
typedef struct {
    uint32_t version;
    uint32_t attempt;
    uint32_t step;
    uint32_t result;
    uint32_t pwr_clock_enabled;
    uint32_t dbp_before;
    uint32_t dbp_after;
    uint32_t dbp_ready;
    uint32_t expected_value;
    uint32_t observed_value;
    uint32_t last_successful_step;
} TlRtcSetupDiagnostics;

typedef struct {
    bool (*is_supported_target)(void *context);
    bool (*read_bdcr)(void *context, TlRtcBdcrState *state);
    /* Must only enable write access; it must not reset the backup domain. */
    bool (*enable_backup_access)(void *context);
    bool (*get_backup_access_diagnostics)(void *context,
                                          TlRtcBackupAccessDiagnostics *diagnostics);
    /* Restores backup-domain write protection after a bootstrap attempt. */
    void (*disable_backup_access)(void *context);
    /* Permitted exclusively when RTCSEL is reset (no selected source). */
    bool (*initialize_empty_domain_lse)(void *context, uint32_t timeout_ms);
    bool (*read_calendar)(void *context, TlRtcCalendar *calendar);
    bool (*write_calendar)(void *context, const TlRtcCalendar *calendar);
    bool (*read_backup)(void *context, uint8_t index, uint32_t *value);
    bool (*write_backup)(void *context, uint8_t index, uint32_t value);
    void *context;
} TlRtcAdapterOps;

typedef struct {
    TlRtcAdapterOps ops;
    TlRtcBdcrState bdcr;
    TlRtcSetupDiagnostics last_setup;
    bool initialized;
} TlRtcAdapter;

typedef struct {
    TlRtcAdapterStatus status;
    TlRtcBdcrState bdcr;
    TlRtcCalendar calendar;
    uint32_t unix_seconds;
    TlRtcTrustMetadata metadata;
    bool metadata_valid;
} TlRtcAdapterDiagnostics;

void tl_rtc_adapter_init(TlRtcAdapter *adapter, const TlRtcAdapterOps *ops);
TlRtcAdapterStatus tl_rtc_adapter_initialize(TlRtcAdapter *adapter);

/* Performs a single explicitly authorised initial LSE/RTC setup.  It may write
 * only an empty RTC clock domain; calendar and BKP metadata are never written. */
TlRtcAdapterStatus tl_rtc_adapter_bootstrap(TlRtcAdapter *adapter,
                                            bool authorized);
TlRtcAdapterStatus tl_rtc_adapter_read_calendar(TlRtcAdapter *adapter,
                                                TlRtcCalendar *calendar,
                                                uint32_t *unix_seconds);
TlRtcAdapterStatus tl_rtc_adapter_read_metadata(TlRtcAdapter *adapter,
                                                TlRtcTrustMetadata *metadata,
                                                bool *is_valid);
TlRtcAdapterStatus tl_rtc_adapter_get_diagnostics(
    TlRtcAdapter *adapter, TlRtcAdapterDiagnostics *diagnostics);

/* Reads an already configured LSE RTC without enabling backup access or
 * initializing an empty backup domain.  Boot verification uses this path so
 * legacy calendar and BKP contents remain observational until a separately
 * authorized UTC setup occurs. */
TlRtcAdapterStatus tl_rtc_adapter_get_diagnostics_read_only(
    TlRtcAdapter *adapter, TlRtcAdapterDiagnostics *diagnostics);

/* Does not perform a calendar or backup write unless authorized is true. */
TlRtcAdapterStatus tl_rtc_adapter_set_utc(TlRtcAdapter *adapter,
                                          bool authorized,
                                          uint32_t unix_seconds,
                                          uint32_t monotonic_ms,
                                          TlRtcTrustCore *trust);
void tl_rtc_adapter_get_last_setup_diagnostics(const TlRtcAdapter *adapter,
                                               TlRtcSetupDiagnostics *diagnostics);

bool tl_rtc_calendar_is_valid(const TlRtcCalendar *calendar);
bool tl_rtc_calendar_to_unix_seconds(const TlRtcCalendar *calendar,
                                     uint32_t *unix_seconds);
bool tl_rtc_calendar_from_unix_seconds(uint32_t unix_seconds,
                                       TlRtcCalendar *calendar);

#endif /* TL_RTC_ADAPTER_H */
