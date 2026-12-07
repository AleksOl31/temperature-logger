#include "rtc_commissioning.h"

#include <string.h>

static bool tl_rtc_commissioning_elapsed(uint32_t now_ms, uint32_t since_ms,
                                         uint32_t interval_ms) {
    return (uint32_t)(now_ms - since_ms) >= interval_ms;
}

static void tl_rtc_commissioning_set_state(TlRtcCommissioning *commissioning,
                                           TlRtcCommissioningState state,
                                           uint32_t now_ms) {
    commissioning->state = state;
    commissioning->state_started_ms = now_ms;
    commissioning->confirm_press_active = false;
}

bool tl_rtc_commissioning_pressed_from_pc13_level(bool pc13_is_high) {
    return !pc13_is_high;
}

void tl_rtc_commissioning_init(TlRtcCommissioning *commissioning,
                               TlRtcCommissioningExecute execute,
                               void *context) {
    if (commissioning == NULL) return;
    memset(commissioning, 0, sizeof(*commissioning));
    commissioning->state = TL_RTC_COMMISSIONING_DISABLED;
    commissioning->execute = execute;
    commissioning->context = context;
    commissioning->last_status = TL_RTC_ADAPTER_NOT_AUTHORIZED;
}

void tl_rtc_commissioning_poll(TlRtcCommissioning *commissioning,
                               bool pressed, uint32_t now_ms) {
    if (commissioning == NULL || commissioning->execute == NULL ||
        commissioning->state == TL_RTC_COMMISSIONING_SUCCEEDED ||
        commissioning->state == TL_RTC_COMMISSIONING_FAILED) return;

    if (!commissioning->raw_initialized) {
        commissioning->raw_initialized = true;
        commissioning->raw_pressed = pressed;
        commissioning->stable_pressed = pressed;
        commissioning->raw_changed_ms = now_ms;
    } else if (pressed != commissioning->raw_pressed) {
        commissioning->raw_pressed = pressed;
        commissioning->raw_changed_ms = now_ms;
    } else if ((!commissioning->debounced_valid ||
                commissioning->stable_pressed != commissioning->raw_pressed) &&
               tl_rtc_commissioning_elapsed(now_ms, commissioning->raw_changed_ms,
                                            TL_RTC_COMMISSIONING_DEBOUNCE_MS)) {
        commissioning->stable_pressed = commissioning->raw_pressed;
        commissioning->debounced_valid = true;
    }

    if (!commissioning->debounced_valid) return;

    /* A button held across reset never arms the operation. */
    if (commissioning->state == TL_RTC_COMMISSIONING_DISABLED) {
        if (!commissioning->stable_pressed) {
            commissioning->released_since_boot = true;
            tl_rtc_commissioning_set_state(commissioning,
                                           TL_RTC_COMMISSIONING_IDLE, now_ms);
        }
        return;
    }

    switch (commissioning->state) {
    case TL_RTC_COMMISSIONING_IDLE:
        if (commissioning->stable_pressed) {
            tl_rtc_commissioning_set_state(commissioning,
                                           TL_RTC_COMMISSIONING_ARMING, now_ms);
        }
        break;
    case TL_RTC_COMMISSIONING_ARMING:
        if (!commissioning->stable_pressed) {
            tl_rtc_commissioning_set_state(commissioning,
                                           TL_RTC_COMMISSIONING_IDLE, now_ms);
        } else if (tl_rtc_commissioning_elapsed(now_ms, commissioning->state_started_ms,
                                                TL_RTC_COMMISSIONING_ARM_HOLD_MS)) {
            tl_rtc_commissioning_set_state(commissioning,
                                           TL_RTC_COMMISSIONING_ARMED, now_ms);
        }
        break;
    case TL_RTC_COMMISSIONING_ARMED:
        if (!commissioning->stable_pressed) {
            tl_rtc_commissioning_set_state(commissioning,
                                           TL_RTC_COMMISSIONING_CONFIRMING, now_ms);
        }
        break;
    case TL_RTC_COMMISSIONING_CONFIRMING:
        if (tl_rtc_commissioning_elapsed(now_ms, commissioning->state_started_ms,
                                         TL_RTC_COMMISSIONING_CONFIRM_WINDOW_MS)) {
            tl_rtc_commissioning_set_state(commissioning,
                                           TL_RTC_COMMISSIONING_IDLE, now_ms);
        } else if (commissioning->stable_pressed) {
            if (!commissioning->confirm_press_active) {
                commissioning->confirm_press_active = true;
                commissioning->confirm_pressed_ms = now_ms;
            } else if (tl_rtc_commissioning_elapsed(
                           now_ms, commissioning->confirm_pressed_ms,
                           TL_RTC_COMMISSIONING_CONFIRM_HOLD_MS)) {
                tl_rtc_commissioning_set_state(commissioning,
                                               TL_RTC_COMMISSIONING_EXECUTING,
                                               now_ms);
            }
        } else {
            commissioning->confirm_press_active = false;
        }
        break;
    case TL_RTC_COMMISSIONING_EXECUTING:
        ++commissioning->attempts;
        commissioning->last_status = commissioning->execute(commissioning,
                                                              commissioning->context);
        tl_rtc_commissioning_set_state(
            commissioning,
            commissioning->last_status == TL_RTC_ADAPTER_OK ?
                TL_RTC_COMMISSIONING_SUCCEEDED : TL_RTC_COMMISSIONING_FAILED,
            now_ms);
        break;
    case TL_RTC_COMMISSIONING_DISABLED:
    case TL_RTC_COMMISSIONING_SUCCEEDED:
    case TL_RTC_COMMISSIONING_FAILED:
    default:
        break;
    }
}

void tl_rtc_commissioning_get_diagnostics(
    const TlRtcCommissioning *commissioning,
    TlRtcCommissioning *diagnostics) {
    if (diagnostics == NULL) return;
    if (commissioning == NULL) {
        memset(diagnostics, 0, sizeof(*diagnostics));
        diagnostics->state = TL_RTC_COMMISSIONING_DISABLED;
        diagnostics->last_status = TL_RTC_ADAPTER_NOT_AUTHORIZED;
        return;
    }
    *diagnostics = *commissioning;
}
