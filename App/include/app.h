#ifndef TL_APP_H
#define TL_APP_H

#include "ds18b20.h"

#include <stdint.h>

extern volatile uint32_t tl_diag_reset_request;
extern volatile uint32_t tl_diag_reset_ack_count;

void tl_app_init(void);
void tl_app_poll(void);
void tl_app_stop(void);
uint32_t tl_app_monotonic_ms(void);
void tl_app_process_diagnostic_requests(TlDs18b20Service *service);

#endif
