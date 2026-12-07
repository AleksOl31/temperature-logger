#ifndef TL_RTC_FAKE_H
#define TL_RTC_FAKE_H

#include "rtc_adapter.h"

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    TlRtcBdcrState bdcr;
    TlRtcCalendar calendar;
    uint32_t backup[20];
    uint8_t write_order[24];
    uint8_t write_count;
    uint8_t calendar_write_count;
    uint8_t backup_access_count;
    uint8_t backup_access_disable_count;
    uint8_t bdcr_read_count;
    uint8_t bdcr_write_count;
    uint8_t prescaler_write_count;
    uint8_t bdrst_attempt_count;
    uint8_t rtcsel_change_attempt_count;
    uint8_t operation_log[96];
    uint8_t operation_count;
    uint8_t fail_bdcr_read_on_count;
    bool target_supported;
    bool fail_backup_access;
    bool fail_empty_init;
    bool fail_bdcr_read;
    bool fail_calendar_read;
    bool fail_calendar_write;
    bool corrupt_calendar_readback;
    bool partial_empty_init;
    bool dbp_already_open;
    uint8_t fail_backup_write_index;
    uint8_t fail_backup_read_index;
    uint8_t drop_backup_write_index;
    uint32_t empty_domain_initializations;
} TlRtcFake;

void tl_rtc_fake_init(TlRtcFake *fake);
TlRtcAdapterOps tl_rtc_fake_ops(TlRtcFake *fake);

#endif /* TL_RTC_FAKE_H */
