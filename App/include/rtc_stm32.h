#ifndef TL_RTC_STM32_H
#define TL_RTC_STM32_H

#include "rtc_adapter.h"

#ifdef TL_TARGET_STM32
bool tl_rtc_stm32_make_adapter(TlRtcAdapter *adapter);

/* Permits only the empty-domain LSE/RTC bootstrap operation.  Calendar and
 * BKP writes remain denied, so this is distinct from the future UTC adapter. */
bool tl_rtc_stm32_make_bootstrap_adapter(TlRtcAdapter *adapter);
/* An adapter for runtime observation only.  All write/initialization callbacks
 * reject their request before touching PWR, BDCR, calendar or BKP registers. */
bool tl_rtc_stm32_make_observer_adapter(TlRtcAdapter *adapter);
#endif

#endif /* TL_RTC_STM32_H */
