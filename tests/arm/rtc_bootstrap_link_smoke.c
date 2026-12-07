/*
 * Retains the BOOTSTRAP-only RTC path in an experimental ARM link image.
 * This function is never referenced by the firmware boot path and therefore
 * cannot configure RTC hardware merely because the image has started.
 */
#include "rtc_stm32.h"

#include <stdint.h>

uint32_t tl_rtc_bootstrap_link_smoke(void) {
    TlRtcAdapter adapter;
    TlRtcAdapterStatus status;

    if (!tl_rtc_stm32_make_bootstrap_adapter(&adapter)) {
        return UINT32_C(1);
    }
    /* The call retains the real bootstrap code but is not executed by main. */
    status = tl_rtc_adapter_bootstrap(&adapter, true);
    return (uint32_t)status;
}
