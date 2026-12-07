#include "rtc_stm32.h"

#ifdef TL_TARGET_STM32

#include "main.h"

#include <string.h>

static RTC_HandleTypeDef tl_rtc_handle;
static TlRtcBackupAccessDiagnostics tl_rtc_backup_access_diagnostics;

static bool tl_rtc_stm32_is_supported_target(void *context) {
    (void)context;
    return true;
}

static TlRtcClockSource tl_rtc_stm32_clock_source(uint32_t bdcr) {
    uint32_t selection = bdcr & RCC_BDCR_RTCSEL;
    if (selection == 0U) return TL_RTC_CLOCK_SOURCE_NONE;
    if (selection == RCC_RTCCLKSOURCE_LSE) return TL_RTC_CLOCK_SOURCE_LSE;
    if (selection == RCC_RTCCLKSOURCE_LSI) return TL_RTC_CLOCK_SOURCE_LSI;
    if (selection == RCC_RTCCLKSOURCE_HSE_DIVX) return TL_RTC_CLOCK_SOURCE_HSE;
    return TL_RTC_CLOCK_SOURCE_UNEXPECTED;
}

static bool tl_rtc_stm32_read_bdcr(void *context, TlRtcBdcrState *state) {
    uint32_t bdcr;
    (void)context;
    if (state == NULL) return false;
    bdcr = RCC->BDCR;
    state->raw_bdcr = bdcr;
    state->clock_source = tl_rtc_stm32_clock_source(bdcr);
    state->lse_ready = (bdcr & RCC_BDCR_LSERDY) != 0U;
    state->rtc_enabled = (bdcr & RCC_BDCR_RTCEN) != 0U;
    return true;
}

static bool tl_rtc_stm32_enable_backup_access(void *context) {
    uint32_t started_ms;
    (void)context;
    memset(&tl_rtc_backup_access_diagnostics, 0,
           sizeof(tl_rtc_backup_access_diagnostics));
    tl_rtc_backup_access_diagnostics.pwr_clock_enabled =
        (RCC->APB1ENR & RCC_APB1ENR_PWREN) != 0U;
    tl_rtc_backup_access_diagnostics.dbp_before = (PWR->CR & PWR_CR_DBP) != 0U;
    __HAL_RCC_PWR_CLK_ENABLE();
    tl_rtc_backup_access_diagnostics.pwr_clock_enabled =
        (RCC->APB1ENR & RCC_APB1ENR_PWREN) != 0U;
    tl_rtc_backup_access_diagnostics.enable_called = 1U;
    HAL_PWR_EnableBkUpAccess();
    started_ms = HAL_GetTick();
    while ((PWR->CR & PWR_CR_DBP) == 0U) {
        if ((uint32_t)(HAL_GetTick() - started_ms) >= 100U) {
            tl_rtc_backup_access_diagnostics.dbp_after = 0U;
            tl_rtc_backup_access_diagnostics.ready = 0U;
            return false;
        }
    }
    tl_rtc_backup_access_diagnostics.dbp_after = 1U;
    tl_rtc_backup_access_diagnostics.ready = 1U;
    return true;
}

static bool tl_rtc_stm32_get_backup_access_diagnostics(
    void *context, TlRtcBackupAccessDiagnostics *diagnostics) {
    (void)context;
    if (diagnostics == NULL) return false;
    *diagnostics = tl_rtc_backup_access_diagnostics;
    return true;
}

static void tl_rtc_stm32_disable_backup_access(void *context) {
    (void)context;
    HAL_PWR_DisableBkUpAccess();
}

static bool tl_rtc_stm32_initialize_empty_domain_lse(void *context,
                                                     uint32_t timeout_ms) {
    uint32_t started_ms;
    (void)context;
    /* A non-zero RTCSEL is never changed here: that would require BDRST. */
    if ((RCC->BDCR & RCC_BDCR_RTCSEL) != 0U) return false;
    SET_BIT(RCC->BDCR, RCC_BDCR_LSEON);
    started_ms = HAL_GetTick();
    while ((RCC->BDCR & RCC_BDCR_LSERDY) == 0U) {
        if ((uint32_t)(HAL_GetTick() - started_ms) >= timeout_ms) return false;
    }
    if ((RCC->BDCR & RCC_BDCR_RTCSEL) != 0U) return false;
    MODIFY_REG(RCC->BDCR, RCC_BDCR_RTCSEL, RCC_RTCCLKSOURCE_LSE);
    SET_BIT(RCC->BDCR, RCC_BDCR_RTCEN);
    tl_rtc_handle.Instance = RTC;
    tl_rtc_handle.Init.HourFormat = RTC_HOURFORMAT_24;
    tl_rtc_handle.Init.AsynchPrediv = 127U;
    tl_rtc_handle.Init.SynchPrediv = 255U;
    tl_rtc_handle.Init.OutPut = RTC_OUTPUT_DISABLE;
    tl_rtc_handle.Init.OutPutPolarity = RTC_OUTPUT_POLARITY_HIGH;
    tl_rtc_handle.Init.OutPutType = RTC_OUTPUT_TYPE_OPENDRAIN;
    return HAL_RTC_Init(&tl_rtc_handle) == HAL_OK;
}

static bool tl_rtc_stm32_read_calendar(void *context, TlRtcCalendar *calendar) {
    RTC_TimeTypeDef time;
    RTC_DateTypeDef date;
    (void)context;
    if (calendar == NULL || HAL_RTC_GetTime(&tl_rtc_handle, &time, RTC_FORMAT_BIN) != HAL_OK ||
        HAL_RTC_GetDate(&tl_rtc_handle, &date, RTC_FORMAT_BIN) != HAL_OK) {
        return false;
    }
    calendar->year = (uint16_t)date.Year + 2000U;
    calendar->month = date.Month;
    calendar->day = date.Date;
    calendar->weekday = date.WeekDay;
    calendar->hour = time.Hours;
    calendar->minute = time.Minutes;
    calendar->second = time.Seconds;
    return true;
}

static bool tl_rtc_stm32_write_calendar(void *context,
                                        const TlRtcCalendar *calendar) {
    RTC_TimeTypeDef time = {0};
    RTC_DateTypeDef date = {0};
    (void)context;
    if (calendar == NULL) return false;
    date.Year = (uint8_t)(calendar->year - 2000U);
    date.Month = calendar->month;
    date.Date = calendar->day;
    date.WeekDay = calendar->weekday;
    time.Hours = calendar->hour;
    time.Minutes = calendar->minute;
    time.Seconds = calendar->second;
    time.TimeFormat = RTC_HOURFORMAT12_AM;
    return HAL_RTC_SetDate(&tl_rtc_handle, &date, RTC_FORMAT_BIN) == HAL_OK &&
           HAL_RTC_SetTime(&tl_rtc_handle, &time, RTC_FORMAT_BIN) == HAL_OK;
}

static bool tl_rtc_stm32_read_backup(void *context, uint8_t index,
                                     uint32_t *value) {
    (void)context;
    if (value == NULL || index > 19U) return false;
    *value = HAL_RTCEx_BKUPRead(&tl_rtc_handle, index);
    return true;
}

static bool tl_rtc_stm32_write_backup(void *context, uint8_t index,
                                      uint32_t value) {
    (void)context;
    if (index > 19U || !tl_rtc_stm32_enable_backup_access(NULL)) return false;
    HAL_RTCEx_BKUPWrite(&tl_rtc_handle, index, value);
    return true;
}

static bool tl_rtc_stm32_observer_write_denied(void *context,
                                                const TlRtcCalendar *calendar) {
    (void)context;
    (void)calendar;
    return false;
}

static bool tl_rtc_stm32_observer_backup_write_denied(void *context,
                                                       uint8_t index,
                                                       uint32_t value) {
    (void)context;
    (void)index;
    (void)value;
    return false;
}

static bool tl_rtc_stm32_observer_backup_access_denied(void *context) {
    (void)context;
    return false;
}

static bool tl_rtc_stm32_observer_backup_access_diagnostics(
    void *context, TlRtcBackupAccessDiagnostics *diagnostics) {
    (void)context;
    if (diagnostics == NULL) return false;
    memset(diagnostics, 0, sizeof(*diagnostics));
    return true;
}

static void tl_rtc_stm32_observer_backup_access_disable(void *context) {
    (void)context;
}

static bool tl_rtc_stm32_observer_empty_domain_denied(void *context,
                                                       uint32_t timeout_ms) {
    (void)context;
    (void)timeout_ms;
    return false;
}

bool tl_rtc_stm32_make_adapter(TlRtcAdapter *adapter) {
    TlRtcAdapterOps ops;
    if (adapter == NULL) return false;
    memset(&tl_rtc_handle, 0, sizeof(tl_rtc_handle));
    tl_rtc_handle.Instance = RTC;
    ops.is_supported_target = tl_rtc_stm32_is_supported_target;
    ops.read_bdcr = tl_rtc_stm32_read_bdcr;
    ops.enable_backup_access = tl_rtc_stm32_enable_backup_access;
    ops.get_backup_access_diagnostics = tl_rtc_stm32_get_backup_access_diagnostics;
    ops.disable_backup_access = tl_rtc_stm32_disable_backup_access;
    ops.initialize_empty_domain_lse = tl_rtc_stm32_initialize_empty_domain_lse;
    ops.read_calendar = tl_rtc_stm32_read_calendar;
    ops.write_calendar = tl_rtc_stm32_write_calendar;
    ops.read_backup = tl_rtc_stm32_read_backup;
    ops.write_backup = tl_rtc_stm32_write_backup;
    ops.context = NULL;
    tl_rtc_adapter_init(adapter, &ops);
    return true;
}

bool tl_rtc_stm32_make_bootstrap_adapter(TlRtcAdapter *adapter) {
    TlRtcAdapterOps ops;

    if (adapter == NULL) return false;
    memset(&tl_rtc_handle, 0, sizeof(tl_rtc_handle));
    tl_rtc_handle.Instance = RTC;
    ops.is_supported_target = tl_rtc_stm32_is_supported_target;
    ops.read_bdcr = tl_rtc_stm32_read_bdcr;
    ops.enable_backup_access = tl_rtc_stm32_enable_backup_access;
    ops.get_backup_access_diagnostics = tl_rtc_stm32_get_backup_access_diagnostics;
    ops.disable_backup_access = tl_rtc_stm32_disable_backup_access;
    ops.initialize_empty_domain_lse = tl_rtc_stm32_initialize_empty_domain_lse;
    ops.read_calendar = tl_rtc_stm32_read_calendar;
    ops.write_calendar = tl_rtc_stm32_observer_write_denied;
    ops.read_backup = tl_rtc_stm32_read_backup;
    ops.write_backup = tl_rtc_stm32_observer_backup_write_denied;
    ops.context = NULL;
    tl_rtc_adapter_init(adapter, &ops);
    return true;
}

bool tl_rtc_stm32_make_observer_adapter(TlRtcAdapter *adapter) {
    TlRtcAdapterOps ops;

    if (adapter == NULL) return false;
    memset(&tl_rtc_handle, 0, sizeof(tl_rtc_handle));
    tl_rtc_handle.Instance = RTC;
    ops.is_supported_target = tl_rtc_stm32_is_supported_target;
    ops.read_bdcr = tl_rtc_stm32_read_bdcr;
    ops.enable_backup_access = tl_rtc_stm32_observer_backup_access_denied;
    ops.get_backup_access_diagnostics = tl_rtc_stm32_observer_backup_access_diagnostics;
    ops.disable_backup_access = tl_rtc_stm32_observer_backup_access_disable;
    ops.initialize_empty_domain_lse = tl_rtc_stm32_observer_empty_domain_denied;
    ops.read_calendar = tl_rtc_stm32_read_calendar;
    ops.write_calendar = tl_rtc_stm32_observer_write_denied;
    ops.read_backup = tl_rtc_stm32_read_backup;
    ops.write_backup = tl_rtc_stm32_observer_backup_write_denied;
    ops.context = NULL;
    tl_rtc_adapter_init(adapter, &ops);
    return true;
}

/* The generated CubeMX MSP route is intentionally not used.  The adapter
 * selects LSE only from RTCSEL=0 and never invokes HAL_RCCEx_PeriphCLKConfig,
 * which could reset an already configured backup domain. */
void HAL_RTC_MspInit(RTC_HandleTypeDef *rtc) {
    (void)rtc;
}

#endif /* TL_TARGET_STM32 */
