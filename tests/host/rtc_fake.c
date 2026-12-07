#include "rtc_fake.h"

#include <string.h>

enum {
    TL_RTC_FAKE_OP_READ_BDCR = 1U,
    TL_RTC_FAKE_OP_ENABLE_BACKUP_ACCESS,
    TL_RTC_FAKE_OP_DISABLE_BACKUP_ACCESS,
    TL_RTC_FAKE_OP_INITIALIZE_EMPTY_DOMAIN,
    TL_RTC_FAKE_OP_READ_CALENDAR,
    TL_RTC_FAKE_OP_WRITE_CALENDAR,
    TL_RTC_FAKE_OP_READ_BACKUP,
    TL_RTC_FAKE_OP_WRITE_BACKUP
};

static void fake_log(TlRtcFake *fake, uint8_t operation) {
    if (fake != NULL && fake->operation_count < sizeof(fake->operation_log)) {
        fake->operation_log[fake->operation_count++] = operation;
    }
}

static bool fake_is_supported_target(void *context) {
    TlRtcFake *fake = context;
    return fake != NULL && fake->target_supported;
}

static bool fake_read_bdcr(void *context, TlRtcBdcrState *state) {
    TlRtcFake *fake = context;
    if (fake == NULL || state == NULL) return false;
    ++fake->bdcr_read_count;
    fake_log(fake, TL_RTC_FAKE_OP_READ_BDCR);
    if (fake->fail_bdcr_read ||
        fake->bdcr_read_count == fake->fail_bdcr_read_on_count) return false;
    *state = fake->bdcr;
    return true;
}

static bool fake_enable_backup_access(void *context) {
    TlRtcFake *fake = context;
    if (fake == NULL) return false;
    ++fake->backup_access_count;
    fake_log(fake, TL_RTC_FAKE_OP_ENABLE_BACKUP_ACCESS);
    return !fake->fail_backup_access;
}

static bool fake_get_backup_access_diagnostics(
    void *context, TlRtcBackupAccessDiagnostics *diagnostics) {
    TlRtcFake *fake = context;
    if (fake == NULL || diagnostics == NULL) return false;
    diagnostics->pwr_clock_enabled = 1U;
    diagnostics->dbp_before = fake->dbp_already_open ? 1U : 0U;
    diagnostics->enable_called = 1U;
    diagnostics->dbp_after = fake->fail_backup_access ? 0U : 1U;
    diagnostics->ready = fake->fail_backup_access ? 0U : 1U;
    return true;
}

static void fake_disable_backup_access(void *context) {
    TlRtcFake *fake = context;
    if (fake == NULL) return;
    ++fake->backup_access_disable_count;
    fake_log(fake, TL_RTC_FAKE_OP_DISABLE_BACKUP_ACCESS);
}

static bool fake_initialize_empty_domain_lse(void *context, uint32_t timeout_ms) {
    TlRtcFake *fake = context;
    (void)timeout_ms;
    if (fake == NULL) return false;
    fake_log(fake, TL_RTC_FAKE_OP_INITIALIZE_EMPTY_DOMAIN);
    if (fake->fail_empty_init ||
        fake->bdcr.clock_source != TL_RTC_CLOCK_SOURCE_NONE) return false;
    ++fake->empty_domain_initializations;
    ++fake->bdcr_write_count; /* LSEON */
    ++fake->bdcr_write_count; /* RTCSEL=LSE */
    ++fake->rtcsel_change_attempt_count;
    ++fake->bdcr_write_count; /* RTCEN */
    ++fake->prescaler_write_count;
    fake->bdcr.clock_source = TL_RTC_CLOCK_SOURCE_LSE;
    fake->bdcr.lse_ready = true;
    fake->bdcr.rtc_enabled = !fake->partial_empty_init;
    return !fake->partial_empty_init;
}

static bool fake_read_calendar(void *context, TlRtcCalendar *calendar) {
    TlRtcFake *fake = context;
    if (fake == NULL || calendar == NULL) return false;
    fake_log(fake, TL_RTC_FAKE_OP_READ_CALENDAR);
    if (fake->fail_calendar_read) return false;
    *calendar = fake->calendar;
    if (fake->corrupt_calendar_readback) calendar->second = 60U;
    return true;
}

static bool fake_write_calendar(void *context, const TlRtcCalendar *calendar) {
    TlRtcFake *fake = context;
    if (fake == NULL || calendar == NULL) return false;
    fake_log(fake, TL_RTC_FAKE_OP_WRITE_CALENDAR);
    if (fake->fail_calendar_write) return false;
    ++fake->calendar_write_count;
    fake->calendar = *calendar;
    return true;
}

static bool fake_read_backup(void *context, uint8_t index, uint32_t *value) {
    TlRtcFake *fake = context;
    if (fake == NULL || value == NULL || index > 19U) {
        return false;
    }
    fake_log(fake, TL_RTC_FAKE_OP_READ_BACKUP);
    if (index == fake->fail_backup_read_index) return false;
    *value = fake->backup[index];
    return true;
}

static bool fake_write_backup(void *context, uint8_t index, uint32_t value) {
    TlRtcFake *fake = context;
    if (fake == NULL || index > 19U) {
        return false;
    }
    fake_log(fake, TL_RTC_FAKE_OP_WRITE_BACKUP);
    if (index == fake->fail_backup_write_index) return false;
    if (fake->write_count < sizeof(fake->write_order)) {
        fake->write_order[fake->write_count++] = index;
    }
    if (index != fake->drop_backup_write_index) fake->backup[index] = value;
    return true;
}

void tl_rtc_fake_init(TlRtcFake *fake) {
    if (fake == NULL) return;
    memset(fake, 0, sizeof(*fake));
    fake->target_supported = true;
    fake->bdcr.clock_source = TL_RTC_CLOCK_SOURCE_LSE;
    fake->bdcr.lse_ready = true;
    fake->bdcr.rtc_enabled = true;
    fake->calendar.year = 2025U;
    fake->calendar.month = 1U;
    fake->calendar.day = 1U;
    fake->calendar.weekday = 3U;
    fake->fail_backup_write_index = UINT8_MAX;
    fake->fail_backup_read_index = UINT8_MAX;
    fake->drop_backup_write_index = UINT8_MAX;
    fake->fail_bdcr_read_on_count = UINT8_MAX;
}

TlRtcAdapterOps tl_rtc_fake_ops(TlRtcFake *fake) {
    TlRtcAdapterOps ops = {
        .is_supported_target = fake_is_supported_target,
        .read_bdcr = fake_read_bdcr,
        .enable_backup_access = fake_enable_backup_access,
        .get_backup_access_diagnostics = fake_get_backup_access_diagnostics,
        .disable_backup_access = fake_disable_backup_access,
        .initialize_empty_domain_lse = fake_initialize_empty_domain_lse,
        .read_calendar = fake_read_calendar,
        .write_calendar = fake_write_calendar,
        .read_backup = fake_read_backup,
        .write_backup = fake_write_backup,
        .context = fake
    };
    return ops;
}
