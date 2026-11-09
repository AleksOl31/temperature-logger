#ifndef TL_MICROSECOND_TIME_H
#define TL_MICROSECOND_TIME_H

#include <stdint.h>

/* TIM2 is a 32-bit counter at 1 MHz. It wraps after 4 294 967 296 us. */
uint32_t tl_microseconds_now(void);

/* Unsigned subtraction gives the elapsed time across one TIM2 wrap. */
uint32_t tl_microseconds_elapsed(uint32_t start_us, uint32_t end_us);

#endif
