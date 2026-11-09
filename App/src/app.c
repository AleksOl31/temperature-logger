#include "app.h"

#include "ds18b20.h"

#ifdef TL_TARGET_STM32
#include "stm32f4xx_hal.h"
#include "onewire_stm32.h"

static TlDs18b20Service ds18b20_service;
#endif

void tl_app_init(void) {
#ifdef TL_TARGET_STM32
    TlOneWireBus bus = tl_onewire_stm32_bus();
    (void)tl_ds18b20_init(&ds18b20_service, &bus, NULL, HAL_GetTick());
#endif
}

void tl_app_poll(void) {
#ifdef TL_TARGET_STM32
    tl_ds18b20_poll(&ds18b20_service, HAL_GetTick());
#endif
}

uint32_t tl_app_monotonic_ms(void) {
#ifdef TL_TARGET_STM32
    return HAL_GetTick();
#else
    return 0U;
#endif
}
