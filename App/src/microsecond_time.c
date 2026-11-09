#include "microsecond_time.h"

#ifdef TL_TARGET_STM32
#include "tim.h"
#endif

uint32_t tl_microseconds_now(void) {
#ifdef TL_TARGET_STM32
    return __HAL_TIM_GET_COUNTER(&htim2);
#else
    return 0U;
#endif
}

uint32_t tl_microseconds_elapsed(uint32_t start_us, uint32_t end_us) {
    return end_us - start_us;
}
