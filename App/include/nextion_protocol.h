#ifndef TL_NEXTION_PROTOCOL_H
#define TL_NEXTION_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ds18b20.h"

enum {
    TL_NEXTION_MAX_CHANNELS = 10U,
    TL_NEXTION_RX_CAPACITY = 192U,
    TL_NEXTION_FRAME_CAPACITY = 96U,
    TL_NEXTION_TX_CAPACITY = 8U,
    TL_NEXTION_TX_COMMAND_CAPACITY = 80U
};

typedef enum {
    TL_NEXTION_BIND_BEGIN = 0U,
    TL_NEXTION_BIND_COMMIT,
    TL_NEXTION_BIND_CANCEL,
    TL_NEXTION_BIND_ASSIGN,
    TL_NEXTION_BIND_REPLACE,
    TL_NEXTION_BIND_REMOVE,
    TL_NEXTION_BIND_ENABLE,
    TL_NEXTION_BIND_NAME,
    /* Read-only requests.  Both return one coherent configuration+registry
       snapshot; the separate verbs make the HMI intent explicit. */
    TL_NEXTION_BIND_GET_CONFIG,
    TL_NEXTION_BIND_GET_SENSORS
} TlNextionBindingAction;

typedef enum {
    TL_NEXTION_EVENT_QUERY,
    TL_NEXTION_EVENT_COUNT,
    TL_NEXTION_EVENT_NAME,
    TL_NEXTION_EVENT_TIME,
    TL_NEXTION_EVENT_OUTPUT,
    TL_NEXTION_EVENT_BINDING,
    TL_NEXTION_EVENT_READY,
    TL_NEXTION_EVENT_PAGE,
    TL_NEXTION_EVENT_ACK,
    /* A documented one-byte bkcmd=3 negative command result.  value holds
       the unmodified Nextion result code. */
    TL_NEXTION_EVENT_COMMAND_ERROR,
    /* These are valid asynchronous binary frames.  They never acknowledge a
       command in the TX queue. */
    TL_NEXTION_EVENT_TEXT_DATA,
    TL_NEXTION_EVENT_NUMBER_DATA,
    TL_NEXTION_EVENT_SERIAL_BUFFER_OVERFLOW,
    TL_NEXTION_EVENT_ERROR
} TlNextionEventKind;

typedef struct {
    TlNextionEventKind kind;
    uint8_t channel;
    uint8_t value;
    uint16_t time[6];
    uint8_t name[15];
    uint16_t request_id;
    uint8_t binding_action;
    TlDs18b20Rom rom;
} TlNextionEvent;

typedef void (*TlNextionEventCallback)(const TlNextionEvent *event, void *context);
/* Complete non-Nextion service line.  It is invoked from foreground poll,
 * never from ISR.  A NULL callback keeps the line unavailable. */
typedef void (*TlNextionServiceLineCallback)(const char *line, void *context);

typedef struct {
    uint8_t kind;
    uint8_t data[TL_NEXTION_TX_COMMAND_CAPACITY];
    uint8_t length;
} TlNextionTxCommand;

typedef enum {
    TL_NEXTION_TX_CLASS_OTHER = 0U,
    TL_NEXTION_TX_CLASS_PERIODIC = 1U,
    TL_NEXTION_TX_CLASS_SNAPSHOT = 2U,
    TL_NEXTION_TX_CLASS_BINDING = 3U
} TlNextionTxClass;

#define TL_NEXTION_TX_CLASS_MASK(kind) (1U << (uint8_t)(kind))

typedef struct {
    uint8_t rx[TL_NEXTION_RX_CAPACITY];
    volatile uint16_t rx_head;
    volatile uint16_t rx_tail;
    uint32_t rx_overflows;
    uint8_t frame[TL_NEXTION_FRAME_CAPACITY];
    uint8_t frame_length;
    uint8_t ff_count;
    TlNextionTxCommand tx[TL_NEXTION_TX_CAPACITY];
    uint8_t tx_head;
    uint8_t tx_tail;
    uint8_t tx_count;
    bool tx_waiting_ack;
    bool ack_quarantined;
    uint32_t tx_dropped;
    uint32_t protocol_errors;
    TlNextionEventCallback callback;
    void *context;
    TlNextionServiceLineCallback service_line_callback;
    void *service_line_context;
} TlNextionProtocol;

void tl_nextion_init(TlNextionProtocol *protocol, TlNextionEventCallback callback,
                     void *context);
void tl_nextion_set_service_line_callback(TlNextionProtocol *protocol,
                                          TlNextionServiceLineCallback callback,
                                          void *context);
/* ISR-safe single-byte producer. Parsing and callbacks run only from poll(). */
void tl_nextion_rx_isr(TlNextionProtocol *protocol, uint8_t byte);
void tl_nextion_poll(TlNextionProtocol *protocol);
bool tl_nextion_queue_text(TlNextionProtocol *protocol, const char *text);
bool tl_nextion_queue_text_class(TlNextionProtocol *protocol, const char *text,
                                 TlNextionTxClass kind);
const TlNextionTxCommand *tl_nextion_current_tx(const TlNextionProtocol *protocol);
void tl_nextion_mark_tx_started(TlNextionProtocol *protocol);
void tl_nextion_ack(TlNextionProtocol *protocol, bool accepted);
void tl_nextion_drop_current_tx(TlNextionProtocol *protocol);
void tl_nextion_cancel_tx(TlNextionProtocol *protocol);
/* Discards queued, not-yet-transmitted commands of selected classes.  A
   command already waiting for ACK is preserved for the caller to close only
   after its physical UART transmission has completed. */
uint8_t tl_nextion_discard_queued_tx(TlNextionProtocol *protocol, uint8_t class_mask);
bool tl_nextion_cancel_waiting_tx(TlNextionProtocol *protocol, uint8_t class_mask);
void tl_nextion_set_ack_quarantine(TlNextionProtocol *protocol, bool enabled);
bool tl_nextion_ack_quarantined(const TlNextionProtocol *protocol);

/* Builds a Nextion text-property assignment, including FF FF FF. */
bool tl_nextion_format_text(uint8_t *out, size_t capacity, const char *component,
                            const char *text, size_t *length);

#endif
