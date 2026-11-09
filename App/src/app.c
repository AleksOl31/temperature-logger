#include "app.h"

#ifdef TL_TARGET_STM32
#include "stm32f4xx_hal.h"
#endif

void tl_app_init(void) {
    /* Future subsystem initialization belongs here. */
}

void tl_app_poll(void) {
    /* Deliberately non-blocking. */
}

uint32_t tl_app_monotonic_ms(void) {
#ifdef TL_TARGET_STM32
    return HAL_GetTick();
#else
    return 0U;
#endif
}
