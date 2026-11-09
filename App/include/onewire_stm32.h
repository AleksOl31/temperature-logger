#ifndef TL_ONEWIRE_STM32_H
#define TL_ONEWIRE_STM32_H

#include "onewire_bus.h"

/* PB5 backend for STM32F446RE.  PB5 must be configured as open-drain. */
TlOneWireBus tl_onewire_stm32_bus(void);

#endif /* TL_ONEWIRE_STM32_H */
