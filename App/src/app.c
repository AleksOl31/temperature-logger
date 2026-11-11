#include "app.h"

#include "ds18b20.h"
#include "poll_indicator.h"
#include "nextion_stm32.h"
#include "channel_model.h"
#include "channel_service.h"

#include <stddef.h>

volatile uint32_t tl_diag_reset_request;
volatile uint32_t tl_diag_reset_ack_count;

void tl_app_process_diagnostic_requests(TlDs18b20Service *service) {
    if (service != NULL && tl_diag_reset_request != 0U) {
        tl_ds18b20_reset_temperature_statistics(service);
        tl_diag_reset_request = 0U;
        ++tl_diag_reset_ack_count;
    }
}

#ifdef TL_TARGET_STM32
#include "main.h"
#include "onewire_stm32.h"

static TlDs18b20Service ds18b20_service;
static TlChannelModel channel_model;
static TlChannelService channel_service;
static TlPollIndicator poll_indicator;

static void tl_app_set_poll_led(void *context, bool on) {
    (void)context;
#if TL_ENABLE_NUCLEO_LD2
    HAL_GPIO_WritePin(USER_LED_GPIO_Port, USER_LED_Pin,
                      on ? GPIO_PIN_SET : GPIO_PIN_RESET);
#else
    (void)on;
#endif
}
#endif

void tl_app_init(void) {
#ifdef TL_TARGET_STM32
    TlOneWireBus bus = tl_onewire_stm32_bus();
    tl_poll_indicator_init(&poll_indicator, TL_ENABLE_NUCLEO_LD2 != 0,
                           tl_app_set_poll_led, NULL);
    (void)tl_ds18b20_init(&ds18b20_service, &bus, NULL, HAL_GetTick());
    tl_channel_model_init(&channel_model);
    tl_channel_service_init(&channel_service, &channel_model);
    tl_ds18b20_set_cycle_started_callback(&ds18b20_service,
                                          tl_poll_indicator_cycle_started,
                                          &poll_indicator);
    tl_nextion_stm32_init(&ds18b20_service, &channel_service, &channel_model, HAL_GetTick());
#endif
}

void tl_app_poll(void) {
#ifdef TL_TARGET_STM32
    tl_ds18b20_poll(&ds18b20_service, HAL_GetTick());
    tl_channel_refresh_measurements(&channel_model, &ds18b20_service, HAL_GetTick());
    tl_app_process_diagnostic_requests(&ds18b20_service);
    tl_poll_indicator_poll(&poll_indicator, HAL_GetTick());
    tl_nextion_stm32_poll(&ds18b20_service, HAL_GetTick());
#endif
}

void tl_app_stop(void) {
#ifdef TL_TARGET_STM32
    tl_ds18b20_stop(&ds18b20_service);
    tl_poll_indicator_stop(&poll_indicator);
#endif
}

uint32_t tl_app_monotonic_ms(void) {
#ifdef TL_TARGET_STM32
    return HAL_GetTick();
#else
    return 0U;
#endif
}
