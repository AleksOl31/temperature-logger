#include "rtc_adapter.h"

#include <stddef.h>
#include <string.h>

static bool tl_rtc_is_leap_year(uint16_t year) {
    return (year % 4U == 0U && year % 100U != 0U) || year % 400U == 0U;
}

static uint8_t tl_rtc_days_in_month(uint16_t year, uint8_t month) {
    static const uint8_t days[] = {31U, 28U, 31U, 30U, 31U, 30U,
                                   31U, 31U, 30U, 31U, 30U, 31U};
    if (month < 1U || month > 12U) return 0U;
    return (month == 2U && tl_rtc_is_leap_year(year)) ? 29U : days[month - 1U];
}

static uint8_t tl_rtc_weekday(uint16_t year, uint8_t month, uint8_t day) {
    static const uint8_t offsets[] = {0U, 3U, 2U, 5U, 0U, 3U,
                                      5U, 1U, 4U, 6U, 2U, 4U};
    uint16_t adjusted = year;
    uint8_t sunday_based;
    if (month < 3U) --adjusted;
    sunday_based = (uint8_t)((adjusted + adjusted / 4U - adjusted / 100U +
                              adjusted / 400U + offsets[month - 1U] + day) % 7U);
    return sunday_based == 0U ? 7U : sunday_based;
}

static bool tl_rtc_ops_are_valid(const TlRtcAdapterOps *ops) {
    return ops != NULL && ops->is_supported_target != NULL &&
           ops->read_bdcr != NULL &&
           ops->enable_backup_access != NULL &&
           ops->get_backup_access_diagnostics != NULL &&
           ops->disable_backup_access != NULL &&
           ops->initialize_empty_domain_lse != NULL &&
           ops->read_calendar != NULL && ops->write_calendar != NULL &&
           ops->read_backup != NULL && ops->write_backup != NULL;
}

static TlRtcAdapterStatus tl_rtc_adapter_refresh_bdcr(TlRtcAdapter *adapter) {
    if (adapter == NULL || !tl_rtc_ops_are_valid(&adapter->ops)) {
        return TL_RTC_ADAPTER_INVALID_ARGUMENT;
    }
    if (!adapter->ops.is_supported_target(adapter->ops.context)) {
        return TL_RTC_ADAPTER_UNSUPPORTED_TARGET;
    }
    if (!adapter->ops.read_bdcr(adapter->ops.context, &adapter->bdcr)) {
        return TL_RTC_ADAPTER_BACKUP_ACCESS_FAILED;
    }
    return TL_RTC_ADAPTER_OK;
}

static bool tl_rtc_adapter_backup_write(TlRtcAdapter *adapter, uint8_t index,
                                        uint32_t value) {
    return adapter->ops.write_backup(adapter->ops.context, index, value);
}

static void tl_rtc_adapter_setup_begin(TlRtcAdapter *adapter) {
    uint32_t attempt;
    if (adapter == NULL) return;
    attempt = adapter->last_setup.attempt + 1U;
    memset(&adapter->last_setup, 0, sizeof(adapter->last_setup));
    adapter->last_setup.version = TL_RTC_SETUP_DIAGNOSTICS_VERSION;
    adapter->last_setup.attempt = attempt;
}

static TlRtcAdapterStatus tl_rtc_adapter_backup_write_checked(
    TlRtcAdapter *adapter, uint8_t index, uint32_t value,
    TlRtcSetupStep write_step, TlRtcSetupStep readback_step,
    TlRtcAdapterStatus write_failed, TlRtcAdapterStatus readback_failed,
    TlRtcAdapterStatus readback_mismatch) {
    uint32_t observed = 0U;

    if (adapter == NULL) return TL_RTC_ADAPTER_INVALID_ARGUMENT;
    adapter->last_setup.step = (uint32_t)write_step;
    adapter->last_setup.expected_value = value;
    adapter->last_setup.observed_value = 0U;
    if (!tl_rtc_adapter_backup_write(adapter, index, value)) {
        adapter->last_setup.result = (uint32_t)write_failed;
        return write_failed;
    }
    adapter->last_setup.step = (uint32_t)readback_step;
    if (!adapter->ops.read_backup(adapter->ops.context, index, &observed)) {
        adapter->last_setup.result = (uint32_t)readback_failed;
        return readback_failed;
    }
    adapter->last_setup.observed_value = observed;
    if (observed != value) {
        adapter->last_setup.result = (uint32_t)readback_mismatch;
        return readback_mismatch;
    }
    adapter->last_setup.last_successful_step = (uint32_t)readback_step;
    return TL_RTC_ADAPTER_OK;
}

static void tl_rtc_adapter_best_effort_invalidate(TlRtcAdapter *adapter) {
    if (adapter != NULL && tl_rtc_ops_are_valid(&adapter->ops)) {
        (void)tl_rtc_adapter_backup_write(adapter, 0U, 0U);
    }
}

void tl_rtc_adapter_init(TlRtcAdapter *adapter, const TlRtcAdapterOps *ops) {
    if (adapter == NULL) return;
    memset(adapter, 0, sizeof(*adapter));
    if (ops != NULL) adapter->ops = *ops;
}

void tl_rtc_adapter_get_last_setup_diagnostics(const TlRtcAdapter *adapter,
                                               TlRtcSetupDiagnostics *diagnostics) {
    if (diagnostics == NULL) return;
    memset(diagnostics, 0, sizeof(*diagnostics));
    if (adapter != NULL) *diagnostics = adapter->last_setup;
}

bool tl_rtc_calendar_is_valid(const TlRtcCalendar *calendar) {
    uint8_t days;
    if (calendar == NULL || calendar->year < 2020U || calendar->year > 2099U ||
        calendar->month < 1U || calendar->month > 12U || calendar->hour > 23U ||
        calendar->minute > 59U || calendar->second > 59U) return false;
    days = tl_rtc_days_in_month(calendar->year, calendar->month);
    return calendar->day >= 1U && calendar->day <= days;
}

bool tl_rtc_calendar_to_unix_seconds(const TlRtcCalendar *calendar,
                                     uint32_t *unix_seconds) {
    uint32_t days = 0U;
    uint16_t year;
    uint8_t month;
    if (!tl_rtc_calendar_is_valid(calendar) || unix_seconds == NULL) return false;
    for (year = 1970U; year < calendar->year; ++year) {
        days += tl_rtc_is_leap_year(year) ? 366U : 365U;
    }
    for (month = 1U; month < calendar->month; ++month) {
        days += tl_rtc_days_in_month(calendar->year, month);
    }
    days += (uint32_t)calendar->day - 1U;
    *unix_seconds = days * 86400U + (uint32_t)calendar->hour * 3600U +
                    (uint32_t)calendar->minute * 60U + calendar->second;
    return tl_rtc_trust_unix_seconds_is_representable(*unix_seconds);
}

bool tl_rtc_calendar_from_unix_seconds(uint32_t unix_seconds,
                                       TlRtcCalendar *calendar) {
    uint32_t days;
    uint32_t seconds;
    uint16_t year = 1970U;
    uint8_t month = 1U;
    if (calendar == NULL || !tl_rtc_trust_unix_seconds_is_representable(unix_seconds)) {
        return false;
    }
    days = unix_seconds / 86400U;
    seconds = unix_seconds % 86400U;
    while (days >= (tl_rtc_is_leap_year(year) ? 366U : 365U)) {
        days -= tl_rtc_is_leap_year(year) ? 366U : 365U;
        ++year;
    }
    while (days >= tl_rtc_days_in_month(year, month)) {
        days -= tl_rtc_days_in_month(year, month);
        ++month;
    }
    calendar->year = year;
    calendar->month = month;
    calendar->day = (uint8_t)(days + 1U);
    calendar->weekday = tl_rtc_weekday(year, month, calendar->day);
    calendar->hour = (uint8_t)(seconds / 3600U);
    calendar->minute = (uint8_t)((seconds / 60U) % 60U);
    calendar->second = (uint8_t)(seconds % 60U);
    return true;
}

TlRtcAdapterStatus tl_rtc_adapter_initialize(TlRtcAdapter *adapter) {
    TlRtcAdapterStatus status = tl_rtc_adapter_refresh_bdcr(adapter);
    if (status != TL_RTC_ADAPTER_OK) return status;
    switch (adapter->bdcr.clock_source) {
    case TL_RTC_CLOCK_SOURCE_LSE:
        if (!adapter->bdcr.lse_ready) return TL_RTC_ADAPTER_LSE_NOT_READY;
        if (!adapter->bdcr.rtc_enabled) return TL_RTC_ADAPTER_RTC_DISABLED;
        adapter->initialized = true;
        return TL_RTC_ADAPTER_OK;
    case TL_RTC_CLOCK_SOURCE_NONE:
        return TL_RTC_ADAPTER_RTC_NOT_CONFIGURED;
    case TL_RTC_CLOCK_SOURCE_LSI:
    case TL_RTC_CLOCK_SOURCE_HSE:
    case TL_RTC_CLOCK_SOURCE_UNEXPECTED:
    default:
        return TL_RTC_ADAPTER_CLOCK_SOURCE_CONFLICT;
    }
}

static TlRtcAdapterStatus tl_rtc_adapter_require_empty_metadata(
    TlRtcAdapter *adapter) {
    uint8_t index;
    uint32_t value;

    for (index = 0U; index < 20U; ++index) {
        if (!adapter->ops.read_backup(adapter->ops.context, index, &value)) {
            return TL_RTC_ADAPTER_BACKUP_READ_FAILED;
        }
        if (value != 0U) return TL_RTC_ADAPTER_BOOTSTRAP_METADATA_NOT_EMPTY;
    }
    return TL_RTC_ADAPTER_OK;
}

TlRtcAdapterStatus tl_rtc_adapter_bootstrap(TlRtcAdapter *adapter,
                                            bool authorized) {
    TlRtcAdapterStatus status;
    bool backup_access_enabled = false;

    if (adapter == NULL || !tl_rtc_ops_are_valid(&adapter->ops)) {
        return TL_RTC_ADAPTER_INVALID_ARGUMENT;
    }
    if (!authorized) return TL_RTC_ADAPTER_NOT_AUTHORIZED;
    status = tl_rtc_adapter_refresh_bdcr(adapter);
    if (status != TL_RTC_ADAPTER_OK) return status;

    switch (adapter->bdcr.clock_source) {
    case TL_RTC_CLOCK_SOURCE_LSE:
        if (!adapter->bdcr.lse_ready) return TL_RTC_ADAPTER_LSE_NOT_READY;
        if (!adapter->bdcr.rtc_enabled) return TL_RTC_ADAPTER_RTC_DISABLED;
        adapter->initialized = true;
        return TL_RTC_ADAPTER_OK;
    case TL_RTC_CLOCK_SOURCE_NONE:
        break;
    case TL_RTC_CLOCK_SOURCE_LSI:
    case TL_RTC_CLOCK_SOURCE_HSE:
    case TL_RTC_CLOCK_SOURCE_UNEXPECTED:
    default:
        return TL_RTC_ADAPTER_CLOCK_SOURCE_CONFLICT;
    }

    status = tl_rtc_adapter_require_empty_metadata(adapter);
    if (status != TL_RTC_ADAPTER_OK) return status;
    if (!adapter->ops.enable_backup_access(adapter->ops.context)) {
        return TL_RTC_ADAPTER_BACKUP_ACCESS_FAILED;
    }
    backup_access_enabled = true;
    status = tl_rtc_adapter_refresh_bdcr(adapter);
    if (status != TL_RTC_ADAPTER_OK) goto done;
    if (adapter->bdcr.clock_source != TL_RTC_CLOCK_SOURCE_NONE) {
        status = TL_RTC_ADAPTER_CLOCK_SOURCE_CONFLICT;
        goto done;
    }
    if (!adapter->ops.initialize_empty_domain_lse(adapter->ops.context,
                                                   TL_RTC_LSE_STARTUP_TIMEOUT_MS)) {
        status = TL_RTC_ADAPTER_BOOTSTRAP_CONFIGURATION_FAILED;
        goto done;
    }
    status = tl_rtc_adapter_refresh_bdcr(adapter);
    if (status != TL_RTC_ADAPTER_OK) goto done;
    if (adapter->bdcr.clock_source != TL_RTC_CLOCK_SOURCE_LSE ||
        !adapter->bdcr.lse_ready || !adapter->bdcr.rtc_enabled) {
        status = TL_RTC_ADAPTER_BOOTSTRAP_CONFIGURATION_FAILED;
        goto done;
    }
    adapter->initialized = true;

done:
    if (backup_access_enabled) adapter->ops.disable_backup_access(adapter->ops.context);
    return status;
}

TlRtcAdapterStatus tl_rtc_adapter_read_calendar(TlRtcAdapter *adapter,
                                                TlRtcCalendar *calendar,
                                                uint32_t *unix_seconds) {
    TlRtcAdapterStatus status;
    if (calendar == NULL || unix_seconds == NULL) return TL_RTC_ADAPTER_INVALID_ARGUMENT;
    status = tl_rtc_adapter_initialize(adapter);
    if (status != TL_RTC_ADAPTER_OK) return status;
    if (!adapter->ops.read_calendar(adapter->ops.context, calendar)) {
        return TL_RTC_ADAPTER_CALENDAR_READ_FAILED;
    }
    return tl_rtc_calendar_to_unix_seconds(calendar, unix_seconds) ?
               TL_RTC_ADAPTER_OK : TL_RTC_ADAPTER_CALENDAR_INVALID;
}

TlRtcAdapterStatus tl_rtc_adapter_read_metadata(TlRtcAdapter *adapter,
                                                TlRtcTrustMetadata *metadata,
                                                bool *is_valid) {
    TlRtcAdapterStatus status;
    if (metadata == NULL || is_valid == NULL) return TL_RTC_ADAPTER_INVALID_ARGUMENT;
    status = tl_rtc_adapter_initialize(adapter);
    if (status != TL_RTC_ADAPTER_OK) return status;
    if (!adapter->ops.read_backup(adapter->ops.context, 0U, &metadata->marker) ||
        !adapter->ops.read_backup(adapter->ops.context, 1U, &metadata->set_unix_seconds) ||
        !adapter->ops.read_backup(adapter->ops.context, 2U, &metadata->crc32)) {
        return TL_RTC_ADAPTER_BACKUP_READ_FAILED;
    }
    *is_valid = tl_rtc_trust_metadata_is_valid(metadata);
    return TL_RTC_ADAPTER_OK;
}

TlRtcAdapterStatus tl_rtc_adapter_get_diagnostics(
    TlRtcAdapter *adapter, TlRtcAdapterDiagnostics *diagnostics) {
    TlRtcAdapterStatus status;
    if (diagnostics == NULL) return TL_RTC_ADAPTER_INVALID_ARGUMENT;
    memset(diagnostics, 0, sizeof(*diagnostics));
    status = tl_rtc_adapter_refresh_bdcr(adapter);
    diagnostics->status = status;
    if (adapter != NULL) diagnostics->bdcr = adapter->bdcr;
    if (status != TL_RTC_ADAPTER_OK) return status;
    status = tl_rtc_adapter_read_calendar(adapter, &diagnostics->calendar,
                                          &diagnostics->unix_seconds);
    diagnostics->status = status;
    if (status != TL_RTC_ADAPTER_OK) return status;
    status = tl_rtc_adapter_read_metadata(adapter, &diagnostics->metadata,
                                          &diagnostics->metadata_valid);
    diagnostics->status = status;
    return status;
}

TlRtcAdapterStatus tl_rtc_adapter_get_diagnostics_read_only(
    TlRtcAdapter *adapter, TlRtcAdapterDiagnostics *diagnostics) {
    TlRtcAdapterStatus status;
    if (diagnostics == NULL) return TL_RTC_ADAPTER_INVALID_ARGUMENT;
    memset(diagnostics, 0, sizeof(*diagnostics));
    status = tl_rtc_adapter_refresh_bdcr(adapter);
    diagnostics->status = status;
    if (adapter != NULL) diagnostics->bdcr = adapter->bdcr;
    if (status != TL_RTC_ADAPTER_OK) return status;
    if (adapter->bdcr.clock_source != TL_RTC_CLOCK_SOURCE_LSE) {
        diagnostics->status = TL_RTC_ADAPTER_CLOCK_SOURCE_CONFLICT;
        return diagnostics->status;
    }
    if (!adapter->bdcr.lse_ready) {
        diagnostics->status = TL_RTC_ADAPTER_LSE_NOT_READY;
        return diagnostics->status;
    }
    if (!adapter->bdcr.rtc_enabled) {
        diagnostics->status = TL_RTC_ADAPTER_RTC_DISABLED;
        return diagnostics->status;
    }
    if (!adapter->ops.read_calendar(adapter->ops.context, &diagnostics->calendar)) {
        diagnostics->status = TL_RTC_ADAPTER_CALENDAR_READ_FAILED;
        return diagnostics->status;
    }
    if (!tl_rtc_calendar_to_unix_seconds(&diagnostics->calendar,
                                         &diagnostics->unix_seconds)) {
        diagnostics->status = TL_RTC_ADAPTER_CALENDAR_INVALID;
        return diagnostics->status;
    }
    if (!adapter->ops.read_backup(adapter->ops.context, 0U,
                                  &diagnostics->metadata.marker) ||
        !adapter->ops.read_backup(adapter->ops.context, 1U,
                                  &diagnostics->metadata.set_unix_seconds) ||
        !adapter->ops.read_backup(adapter->ops.context, 2U,
                                  &diagnostics->metadata.crc32)) {
        diagnostics->status = TL_RTC_ADAPTER_BACKUP_READ_FAILED;
        return diagnostics->status;
    }
    diagnostics->metadata_valid =
        tl_rtc_trust_metadata_is_valid(&diagnostics->metadata);
    diagnostics->status = TL_RTC_ADAPTER_OK;
    return diagnostics->status;
}

TlRtcAdapterStatus tl_rtc_adapter_set_utc(TlRtcAdapter *adapter,
                                          bool authorized,
                                          uint32_t unix_seconds,
                                          uint32_t monotonic_ms,
                                          TlRtcTrustCore *trust) {
    TlRtcCalendar requested;
    TlRtcCalendar observed;
    TlRtcTrustMetadata metadata;
    TlRtcTrustMetadata verified;
    TlRtcTrustObservation observation;
    TlRtcBackupAccessDiagnostics access;
    TlRtcAdapterStatus status;
    uint32_t observed_seconds;
    if (adapter == NULL || trust == NULL) return TL_RTC_ADAPTER_INVALID_ARGUMENT;
    if (!authorized) return TL_RTC_ADAPTER_NOT_AUTHORIZED;
    if (!tl_rtc_calendar_from_unix_seconds(unix_seconds, &requested)) {
        return TL_RTC_ADAPTER_UTC_OUT_OF_RANGE;
    }
    tl_rtc_adapter_setup_begin(adapter);
    status = tl_rtc_adapter_initialize(adapter);
    if (status != TL_RTC_ADAPTER_OK) {
        adapter->last_setup.result = (uint32_t)status;
        return status;
    }
    adapter->last_setup.step = TL_RTC_SETUP_STEP_DBP_ENABLE;
    if (!adapter->ops.enable_backup_access(adapter->ops.context)) {
        adapter->last_setup.result = TL_RTC_ADAPTER_DBP_NOT_READY;
        return TL_RTC_ADAPTER_DBP_NOT_READY;
    }
    memset(&access, 0, sizeof(access));
    if (!adapter->ops.get_backup_access_diagnostics(adapter->ops.context, &access) ||
        access.ready == 0U) {
        adapter->last_setup.result = TL_RTC_ADAPTER_DBP_NOT_READY;
        return TL_RTC_ADAPTER_DBP_NOT_READY;
    }
    adapter->last_setup.pwr_clock_enabled = access.pwr_clock_enabled;
    adapter->last_setup.dbp_before = access.dbp_before;
    adapter->last_setup.dbp_after = access.dbp_after;
    adapter->last_setup.dbp_ready = access.ready;
    adapter->last_setup.last_successful_step = TL_RTC_SETUP_STEP_DBP_ENABLE;
    status = tl_rtc_adapter_backup_write_checked(
        adapter, 0U, 0U, TL_RTC_SETUP_STEP_BKP0_INVALIDATE,
        TL_RTC_SETUP_STEP_BKP0_INVALIDATE,
        TL_RTC_ADAPTER_BKP0_INVALIDATE_WRITE_FAILED,
        TL_RTC_ADAPTER_BKP0_INVALIDATE_READBACK_FAILED,
        TL_RTC_ADAPTER_BKP0_INVALIDATE_READBACK_MISMATCH);
    if (status != TL_RTC_ADAPTER_OK) {
        return status;
    }
    adapter->last_setup.step = TL_RTC_SETUP_STEP_CALENDAR_WRITE;
    if (!adapter->ops.write_calendar(adapter->ops.context, &requested)) {
        adapter->last_setup.result = TL_RTC_ADAPTER_CALENDAR_WRITE_FAILED;
        return TL_RTC_ADAPTER_CALENDAR_WRITE_FAILED;
    }
    adapter->last_setup.step = TL_RTC_SETUP_STEP_CALENDAR_VERIFY;
    if (!adapter->ops.read_calendar(adapter->ops.context, &observed)) {
        tl_rtc_adapter_best_effort_invalidate(adapter);
        adapter->last_setup.result = TL_RTC_ADAPTER_CALENDAR_READ_FAILED;
        return TL_RTC_ADAPTER_CALENDAR_READ_FAILED;
    }
    if (!tl_rtc_calendar_to_unix_seconds(&observed, &observed_seconds) ||
        observed_seconds < unix_seconds ||
        observed_seconds - unix_seconds > TL_RTC_SETUP_READBACK_TOLERANCE_SECONDS) {
        tl_rtc_adapter_best_effort_invalidate(adapter);
        adapter->last_setup.result = TL_RTC_ADAPTER_CALENDAR_VERIFY_FAILED;
        return TL_RTC_ADAPTER_CALENDAR_VERIFY_FAILED;
    }
    adapter->last_setup.last_successful_step = TL_RTC_SETUP_STEP_CALENDAR_VERIFY;
    tl_rtc_trust_metadata_prepare(&metadata, observed_seconds);
    status = tl_rtc_adapter_backup_write_checked(
        adapter, 1U, metadata.set_unix_seconds, TL_RTC_SETUP_STEP_BKP1_WRITE,
        TL_RTC_SETUP_STEP_BKP1_READBACK, TL_RTC_ADAPTER_BKP1_WRITE_FAILED,
        TL_RTC_ADAPTER_BKP1_READBACK_FAILED,
        TL_RTC_ADAPTER_BKP1_READBACK_MISMATCH);
    if (status != TL_RTC_ADAPTER_OK) {
        tl_rtc_adapter_best_effort_invalidate(adapter);
        return status;
    }
    status = tl_rtc_adapter_backup_write_checked(
        adapter, 2U, metadata.crc32, TL_RTC_SETUP_STEP_BKP2_WRITE,
        TL_RTC_SETUP_STEP_BKP2_READBACK, TL_RTC_ADAPTER_BKP2_WRITE_FAILED,
        TL_RTC_ADAPTER_BKP2_READBACK_FAILED,
        TL_RTC_ADAPTER_BKP2_READBACK_MISMATCH);
    if (status != TL_RTC_ADAPTER_OK) {
        tl_rtc_adapter_best_effort_invalidate(adapter);
        return status;
    }
    status = tl_rtc_adapter_backup_write_checked(
        adapter, 0U, metadata.marker, TL_RTC_SETUP_STEP_BKP0_COMMIT_WRITE,
        TL_RTC_SETUP_STEP_BKP0_COMMIT_READBACK, TL_RTC_ADAPTER_BKP0_WRITE_FAILED,
        TL_RTC_ADAPTER_BKP0_READBACK_FAILED,
        TL_RTC_ADAPTER_BKP0_READBACK_MISMATCH);
    if (status != TL_RTC_ADAPTER_OK) {
        tl_rtc_adapter_best_effort_invalidate(adapter);
        return status;
    }
    verified = metadata;
    if (!tl_rtc_trust_metadata_is_valid(&verified)) {
        tl_rtc_adapter_best_effort_invalidate(adapter);
        adapter->last_setup.result = TL_RTC_ADAPTER_BACKUP_VERIFY_FAILED;
        return TL_RTC_ADAPTER_BACKUP_VERIFY_FAILED;
    }
    observation.clock_ready = true;
    observation.calendar_valid = true;
    observation.unix_seconds = observed_seconds;
    observation.monotonic_ms = monotonic_ms;
    tl_rtc_trust_init(trust, &verified, &observation);
    if (trust->state != TL_RTC_TRUST_VERIFYING) {
        adapter->last_setup.result = TL_RTC_ADAPTER_BACKUP_VERIFY_FAILED;
        return TL_RTC_ADAPTER_BACKUP_VERIFY_FAILED;
    }
    adapter->last_setup.step = TL_RTC_SETUP_STEP_TRUST_VERIFYING;
    adapter->last_setup.last_successful_step = TL_RTC_SETUP_STEP_TRUST_VERIFYING;
    adapter->last_setup.result = TL_RTC_ADAPTER_OK;
    return TL_RTC_ADAPTER_OK;
}
