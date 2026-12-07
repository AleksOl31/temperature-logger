#ifndef TL_RTC_COMMISSIONING_H
#define TL_RTC_COMMISSIONING_H

#include "rtc_adapter.h"

#include <stdbool.h>
#include <stdint.h>

/* The values are deliberately long enough to make an accidental sequence
 * implausible, while all waiting remains a foreground, non-blocking poll. */
enum {
    TL_RTC_COMMISSIONING_DEBOUNCE_MS = 30U,
    TL_RTC_COMMISSIONING_ARM_HOLD_MS = 2000U,
    TL_RTC_COMMISSIONING_CONFIRM_HOLD_MS = 2000U,
    TL_RTC_COMMISSIONING_CONFIRM_WINDOW_MS = 5000U
};

typedef enum {
    TL_RTC_COMMISSIONING_DISABLED = 0,
    TL_RTC_COMMISSIONING_IDLE,
    TL_RTC_COMMISSIONING_ARMING,
    TL_RTC_COMMISSIONING_ARMED,
    TL_RTC_COMMISSIONING_CONFIRMING,
    TL_RTC_COMMISSIONING_EXECUTING,
    TL_RTC_COMMISSIONING_SUCCEEDED,
    TL_RTC_COMMISSIONING_FAILED
} TlRtcCommissioningState;

typedef struct TlRtcCommissioning TlRtcCommissioning;

typedef TlRtcAdapterStatus (*TlRtcCommissioningExecute)(
    TlRtcCommissioning *commissioning, void *context);

struct TlRtcCommissioning {
    TlRtcCommissioningState state;
    TlRtcCommissioningExecute execute;
    void *context;
    bool raw_initialized;
    bool debounced_valid;
    bool raw_pressed;
    bool stable_pressed;
    bool released_since_boot;
    bool confirm_press_active;
    uint32_t raw_changed_ms;
    uint32_t state_started_ms;
    uint32_t confirm_pressed_ms;
    uint32_t attempts;
    TlRtcAdapterStatus last_status;
    TlRtcBdcrState initial_bdcr;
    TlRtcBdcrState final_bdcr;
    bool initial_bdcr_valid;
    bool final_bdcr_valid;
    bool lse_ready_after_attempt;
    bool prescalers_configured;
};

/* NUCLEO-F446RE B1 drives PC13 low while physically pressed.  Keep this
 * electrical adaptation at the commissioning boundary: the state machine
 * itself always receives true for a physically pressed button. */
bool tl_rtc_commissioning_pressed_from_pc13_level(bool pc13_is_high);

void tl_rtc_commissioning_init(TlRtcCommissioning *commissioning,
                               TlRtcCommissioningExecute execute,
                               void *context);
/* pressed is true for the physical, active level.  All time differences use
 * unsigned arithmetic and are therefore safe across HAL_GetTick rollover. */
void tl_rtc_commissioning_poll(TlRtcCommissioning *commissioning,
                               bool pressed, uint32_t now_ms);
void tl_rtc_commissioning_get_diagnostics(
    const TlRtcCommissioning *commissioning,
    TlRtcCommissioning *diagnostics);

#endif /* TL_RTC_COMMISSIONING_H */
