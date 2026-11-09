#ifndef TL_APP_H
#define TL_APP_H

#include <stdint.h>

void tl_app_init(void);
void tl_app_poll(void);
uint32_t tl_app_monotonic_ms(void);

#endif
