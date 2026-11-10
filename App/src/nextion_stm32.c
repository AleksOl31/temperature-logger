#include "nextion_stm32.h"

#include "nextion_display.h"
#include "nextion_protocol.h"
#include "usart.h"

#include <stdio.h>
#include <string.h>

enum { TL_NEXTION_UPDATE_PERIOD_MS = 1000U, TL_NEXTION_ACK_TIMEOUT_MS = 500U };

volatile TlNextionDiagnostics tl_nextion_diagnostics;

static TlNextionProtocol protocol;
static uint8_t rx_byte;
static volatile bool rx_armed;
static volatile bool tx_busy;
static bool refresh_active;
static bool refresh_requested;
static uint8_t refresh_index;
static uint8_t accepted_count = 10U;
static uint8_t current_page;
static uint32_t next_update_ms;
static uint32_t tx_ack_deadline_ms;

static bool tl_nextion_time_reached(uint32_t now_ms, uint32_t deadline_ms) {
    return (int32_t)(now_ms - deadline_ms) >= 0;
}

static void tl_nextion_arm_rx(void) {
    HAL_StatusTypeDef result;
    if (rx_armed) {
        return;
    }
    result = HAL_UART_Receive_IT(&huart1, &rx_byte, 1U);
    if (result == HAL_OK) {
        rx_armed = true;
    } else if (result != HAL_BUSY) {
        ++tl_nextion_diagnostics.uart_errors;
    }
}

static void tl_nextion_event(const TlNextionEvent *event, void *context) {
    (void)context;
    if (event->kind == TL_NEXTION_EVENT_ACK) {
        ++tl_nextion_diagnostics.link_recoveries;
        return;
    }
    if (event->kind == TL_NEXTION_EVENT_ERROR) {
        ++tl_nextion_diagnostics.invalid_frames;
        return;
    }
    if (event->kind == TL_NEXTION_EVENT_QUERY || event->kind == TL_NEXTION_EVENT_READY ||
        event->kind == TL_NEXTION_EVENT_PAGE) {
        if (event->kind == TL_NEXTION_EVENT_READY) {
            ++tl_nextion_diagnostics.link_resets;
            tl_nextion_cancel_tx(&protocol);
            tx_busy = false;
        }
        if (event->kind == TL_NEXTION_EVENT_PAGE) {
            current_page = event->value;
        }
        refresh_requested = true;
        return;
    }
    ++tl_nextion_diagnostics.received_commands;
    if (event->kind == TL_NEXTION_EVENT_COUNT) {
        accepted_count = event->value;
        refresh_requested = true;
    }
    /* Names, RTC and external output have no Stage 3A backend.  In particular,
       cfg.req/timeReq are deliberately not cleared: this avoids a false ACK. */
}

static bool tl_nextion_queue_value(const char *component, const char *value) {
    char command[TL_NEXTION_TX_COMMAND_CAPACITY];
    int length = snprintf(command, sizeof(command), "%s.txt=\"%s\"", component, value);
    return length > 0 && (size_t)length < sizeof(command) &&
           tl_nextion_queue_text(&protocol, command);
}

static bool tl_nextion_queue_number(const char *component, uint32_t value) {
    char command[TL_NEXTION_TX_COMMAND_CAPACITY];
    int length = snprintf(command, sizeof(command), "%s.val=%lu", component, (unsigned long)value);
    return length > 0 && (size_t)length < sizeof(command) &&
           tl_nextion_queue_text(&protocol, command);
}

static void tl_nextion_pump_snapshot(TlDs18b20Service *service, uint32_t now_ms) {
    TlNextionDisplaySlot slots[TL_NEXTION_DISPLAY_SLOTS];
    char component[10];
    bool queued;

    if (!refresh_active) {
        return;
    }
    tl_nextion_build_display_slots(service, now_ms, slots);
    while (protocol.tx_count < TL_NEXTION_TX_CAPACITY && refresh_index < 13U) {
        if (refresh_index < TL_NEXTION_DISPLAY_SLOTS) {
            (void)snprintf(component, sizeof(component), "mon.v%u", (unsigned)(refresh_index + 1U));
            queued = tl_nextion_queue_value(component, slots[refresh_index].text);
        } else if (refresh_index == 10U) {
            queued = tl_nextion_queue_number("cfg.accept", accepted_count);
        } else if (refresh_index == 11U) {
            queued = tl_nextion_queue_number("cfg.out", 2U);
        } else {
            queued = tl_nextion_queue_number("cfg.age", 0U);
        }
        if (!queued) {
            break;
        }
        ++refresh_index;
    }
    if (refresh_index == 13U && protocol.tx_count == 0U && !tx_busy) {
        refresh_active = false;
        ++tl_nextion_diagnostics.temperature_updates;
    }
}

static void tl_nextion_start_tx(uint32_t now_ms) {
    const TlNextionTxCommand *command = tl_nextion_current_tx(&protocol);
    HAL_StatusTypeDef result;
    if (tx_busy || command == NULL) {
        return;
    }
    result = HAL_UART_Transmit_IT(&huart1, (uint8_t *)command->data, command->length);
    if (result == HAL_OK) {
        tx_busy = true;
        tl_nextion_mark_tx_started(&protocol);
        tx_ack_deadline_ms = now_ms + TL_NEXTION_ACK_TIMEOUT_MS;
        ++tl_nextion_diagnostics.tx_commands;
    } else if (result == HAL_BUSY) {
        ++tl_nextion_diagnostics.tx_retries;
    } else {
        ++tl_nextion_diagnostics.tx_errors;
        tl_nextion_drop_current_tx(&protocol);
    }
}

void tl_nextion_stm32_init(TlDs18b20Service *service, uint32_t now_ms) {
    (void)service;
    memset((void *)&tl_nextion_diagnostics, 0, sizeof(tl_nextion_diagnostics));
    tl_nextion_init(&protocol, tl_nextion_event, NULL);
    rx_armed = false;
    tx_busy = false;
    refresh_active = false;
    refresh_requested = true;
    refresh_index = 0U;
    accepted_count = 10U;
    current_page = 0U;
    next_update_ms = now_ms;
    tl_nextion_arm_rx();
}

void tl_nextion_stm32_poll(TlDs18b20Service *service, uint32_t now_ms) {
    tl_nextion_poll(&protocol);
    tl_nextion_diagnostics.rx_overflows = protocol.rx_overflows;
    tl_nextion_diagnostics.invalid_frames = protocol.protocol_errors;
    tl_nextion_arm_rx();
    if (protocol.tx_waiting_ack && !tx_busy && tl_nextion_time_reached(now_ms, tx_ack_deadline_ms)) {
        tl_nextion_drop_current_tx(&protocol);
        ++tl_nextion_diagnostics.tx_errors;
    }
    if (refresh_requested || tl_nextion_time_reached(now_ms, next_update_ms)) {
        if (!refresh_active) {
            refresh_active = true;
            refresh_requested = false;
            refresh_index = 0U;
            next_update_ms = now_ms + TL_NEXTION_UPDATE_PERIOD_MS;
        }
    }
    (void)current_page; /* mon.v* are global components, safe across page changes. */
    tl_nextion_pump_snapshot(service, now_ms);
    tl_nextion_start_tx(now_ms);
}

void tl_nextion_stm32_rx_complete(void) {
    rx_armed = false;
    tl_nextion_rx_isr(&protocol, rx_byte);
    tl_nextion_arm_rx();
}

void tl_nextion_stm32_tx_complete(void) {
    tx_busy = false;
}

void tl_nextion_stm32_uart_error(void) {
    rx_armed = false;
    tx_busy = false;
    ++tl_nextion_diagnostics.uart_errors;
    (void)HAL_UART_AbortReceive_IT(&huart1);
    tl_nextion_arm_rx();
}
