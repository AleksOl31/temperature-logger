#include "nextion_protocol.h"

#include <stdio.h>
#include <string.h>

static void tl_nextion_event(TlNextionProtocol *protocol, TlNextionEvent *event) {
    if (protocol->callback != NULL) {
        protocol->callback(event, protocol->context);
    }
}

static bool tl_nextion_number(const uint8_t **text, uint16_t *value) {
    uint32_t result = 0U;
    if (**text < '0' || **text > '9') {
        return false;
    }
    while (**text >= '0' && **text <= '9') {
        result = result * 10U + (uint32_t)(**text - '0');
        if (result > UINT16_MAX) {
            return false;
        }
        ++*text;
    }
    *value = (uint16_t)result;
    return true;
}

static int tl_nextion_hex(uint8_t value) {
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'A' && value <= 'F') return value - 'A' + 10;
    return -1;
}

static bool tl_nextion_binding(const uint8_t *text, TlNextionEvent *event) {
    /* B,<verb>,request[,channel[,argument]].  GETCFG and GETSENSORS are
       intentionally read-only and return the same frozen complete snapshot. */
    static const char *const verbs[] = {"BEGIN", "COMMIT", "CANCEL", "ASSIGN", "REPLACE", "REMOVE", "ENABLE", "NAME", "GETCFG", "GETSENSORS"};
    uint16_t value;
    uint8_t verb = 0U;
    text += 2U;
    while (verb < (uint8_t)(sizeof(verbs) / sizeof(verbs[0])) &&
           strncmp((const char *)text, verbs[verb], strlen(verbs[verb])) != 0) ++verb;
    if (verb == (uint8_t)(sizeof(verbs) / sizeof(verbs[0]))) return false;
    text += strlen(verbs[verb]);
    if (*text++ != ',' || !tl_nextion_number(&text, &event->request_id)) return false;
    event->binding_action = verb;
    if (verb <= TL_NEXTION_BIND_CANCEL || verb == TL_NEXTION_BIND_GET_CONFIG ||
        verb == TL_NEXTION_BIND_GET_SENSORS) return *text == '\0';
    if (*text++ != ',' || !tl_nextion_number(&text, &value) || value < 1U || value > 10U) return false;
    event->channel = (uint8_t)value;
    if (verb == 5U) return *text == '\0';
    if (*text++ != ',') return false;
    if (verb == 6U) return tl_nextion_number(&text, &value) && value <= 1U && *text == '\0' && ((event->value = (uint8_t)value), true);
    if (verb == 7U) { size_t length = strlen((const char *)text); if (length == 0U || length > 14U) return false; memcpy(event->name, text, length); return true; }
    if (strlen((const char *)text) != 16U) return false;
    for (uint8_t i = 0U; i < TL_DS18B20_ROM_SIZE; ++i) { int hi = tl_nextion_hex(text[2U*i]), lo = tl_nextion_hex(text[2U*i+1U]); if (hi < 0 || lo < 0) return false; event->rom.bytes[i] = (uint8_t)((hi << 4U) | lo); }
    return true;
}

static void tl_nextion_parse_text(TlNextionProtocol *protocol) {
    TlNextionEvent event = {0};
    const uint8_t *text = protocol->frame;
    uint16_t value;
    if (protocol->frame_length >= 4U && memcmp(text, "UTC,", 4U) == 0) {
        if (protocol->service_line_callback == NULL) {
            ++protocol->protocol_errors;
        } else {
            protocol->service_line_callback((const char *)text,
                                            protocol->service_line_context);
        }
        return;
    }
    if (protocol->frame_length < 4U || memcmp(text, "TR,", 3U) != 0) {
        ++protocol->protocol_errors;
        return;
    }
    text += 3U;
    if (strcmp((const char *)protocol->frame, "TR,Q") == 0) {
        event.kind = TL_NEXTION_EVENT_QUERY;
    } else if (text[0] == 'B' && text[1] == ',') {
        if (!tl_nextion_binding(text, &event)) { ++protocol->protocol_errors; return; }
        event.kind = TL_NEXTION_EVENT_BINDING;
    } else if ((text[0] == 'C' || text[0] == 'O') && text[1] == ',') {
        uint8_t command = text[0];
        text += 2U;
        if (!tl_nextion_number(&text, &value) || *text != '\0' ||
            (command == 'C' && (value < 1U || value > 10U)) ||
            (command == 'O' && value > 1U)) {
            ++protocol->protocol_errors;
            return;
        }
        event.kind = command == 'C' ? TL_NEXTION_EVENT_COUNT : TL_NEXTION_EVENT_OUTPUT;
        event.value = (uint8_t)value;
    } else if (text[0] == 'N' && text[1] == ',') {
        size_t length;
        text += 2U;
        if (!tl_nextion_number(&text, &value) || value < 1U || value > 10U ||
            *text++ != ',') {
            ++protocol->protocol_errors;
            return;
        }
        length = strlen((const char *)text);
        if (length == 0U || length > 14U) {
            ++protocol->protocol_errors;
            return;
        }
        memcpy(event.name, text, length);
        event.name[length] = '\0';
        event.kind = TL_NEXTION_EVENT_NAME;
        event.channel = (uint8_t)value;
    } else if (text[0] == 'T' && text[1] == ',') {
        text += 2U;
        for (uint8_t index = 0U; index < 6U; ++index) {
            if (!tl_nextion_number(&text, &event.time[index]) ||
                (index < 5U && *text++ != ',')) {
                ++protocol->protocol_errors;
                return;
            }
        }
        if (*text != '\0') {
            ++protocol->protocol_errors;
            return;
        }
        event.kind = TL_NEXTION_EVENT_TIME;
    } else {
        ++protocol->protocol_errors;
        return;
    }
    tl_nextion_event(protocol, &event);
}

static bool tl_nextion_command_error_code(uint8_t code) {
    switch (code) {
    case 0x00U: case 0x02U: case 0x03U: case 0x04U: case 0x05U: case 0x06U:
    case 0x09U: case 0x11U: case 0x12U: case 0x1AU: case 0x1BU: case 0x1CU:
    case 0x1DU: case 0x1EU: case 0x1FU: case 0x20U: case 0x23U:
        return true;
    default:
        return false;
    }
}

static void tl_nextion_dispatch_binary(TlNextionProtocol *protocol) {
    TlNextionEvent event = {0};
    if ((protocol->frame_length == 1U && protocol->frame[0] == 0x88U) ||
        (protocol->frame_length == 3U && protocol->frame[0] == 0x00U &&
         protocol->frame[1] == 0x00U && protocol->frame[2] == 0x00U)) {
        event.kind = TL_NEXTION_EVENT_READY;
    } else if (protocol->frame_length == 2U && protocol->frame[0] == 0x66U) {
        event.kind = TL_NEXTION_EVENT_PAGE;
        event.value = protocol->frame[1];
    } else if (protocol->frame_length == 1U && protocol->frame[0] == 0x01U) {
        event.kind = TL_NEXTION_EVENT_ACK;
        tl_nextion_ack(protocol, true);
    } else if (protocol->frame_length == 1U &&
               tl_nextion_command_error_code(protocol->frame[0])) {
        event.kind = TL_NEXTION_EVENT_COMMAND_ERROR;
        event.value = protocol->frame[0];
    } else if (protocol->frame_length == 1U && protocol->frame[0] == 0x24U) {
        event.kind = TL_NEXTION_EVENT_SERIAL_BUFFER_OVERFLOW;
    } else if (protocol->frame_length >= 1U && protocol->frame[0] == 0x70U) {
        event.kind = TL_NEXTION_EVENT_TEXT_DATA;
    } else if (protocol->frame_length == 5U && protocol->frame[0] == 0x71U) {
        event.kind = TL_NEXTION_EVENT_NUMBER_DATA;
    } else if (protocol->frame_length > 0U) {
        event.kind = TL_NEXTION_EVENT_ERROR;
        ++protocol->protocol_errors;
    } else {
        return;
    }
    tl_nextion_event(protocol, &event);
}

void tl_nextion_init(TlNextionProtocol *protocol, TlNextionEventCallback callback,
                     void *context) {
    memset(protocol, 0, sizeof(*protocol));
    protocol->callback = callback;
    protocol->context = context;
}

void tl_nextion_set_service_line_callback(TlNextionProtocol *protocol,
                                          TlNextionServiceLineCallback callback,
                                          void *context) {
    if (protocol == NULL) return;
    protocol->service_line_callback = callback;
    protocol->service_line_context = context;
}

void tl_nextion_rx_isr(TlNextionProtocol *protocol, uint8_t byte) {
    uint16_t next = (uint16_t)((protocol->rx_head + 1U) % TL_NEXTION_RX_CAPACITY);
    if (next == protocol->rx_tail) {
        ++protocol->rx_overflows;
        return;
    }
    protocol->rx[protocol->rx_head] = byte;
    protocol->rx_head = next;
}

void tl_nextion_poll(TlNextionProtocol *protocol) {
    while (protocol->rx_tail != protocol->rx_head) {
        uint8_t byte = protocol->rx[protocol->rx_tail];
        protocol->rx_tail = (uint16_t)((protocol->rx_tail + 1U) % TL_NEXTION_RX_CAPACITY);
        if (byte == 0xFFU) {
            if (++protocol->ff_count == 3U) {
                tl_nextion_dispatch_binary(protocol);
                protocol->frame_length = 0U;
                protocol->ff_count = 0U;
            }
            continue;
        }
        while (protocol->ff_count > 0U) {
            if (protocol->frame_length >= TL_NEXTION_FRAME_CAPACITY - 1U) {
                protocol->frame_length = 0U;
                ++protocol->protocol_errors;
                break;
            }
            protocol->frame[protocol->frame_length++] = 0xFFU;
            --protocol->ff_count;
        }
        if (byte == '\n' && protocol->frame_length > 0U &&
            protocol->frame[protocol->frame_length - 1U] == '\r') {
            protocol->frame[protocol->frame_length - 1U] = '\0';
            tl_nextion_parse_text(protocol);
            protocol->frame_length = 0U;
        } else if (protocol->frame_length < TL_NEXTION_FRAME_CAPACITY - 1U) {
            protocol->frame[protocol->frame_length++] = byte;
        } else {
            protocol->frame_length = 0U;
            ++protocol->protocol_errors;
        }
    }
}

bool tl_nextion_queue_text_class(TlNextionProtocol *protocol, const char *text,
                                 TlNextionTxClass kind) {
    TlNextionTxCommand *command;
    size_t length = strlen(text);
    if (length + 3U > TL_NEXTION_TX_COMMAND_CAPACITY ||
        protocol->tx_count >= TL_NEXTION_TX_CAPACITY) {
        ++protocol->tx_dropped;
        return false;
    }
    command = &protocol->tx[protocol->tx_head];
    command->kind = (uint8_t)kind;
    memcpy(command->data, text, length);
    memset(command->data + length, 0xFF, 3U);
    command->length = (uint8_t)(length + 3U);
    protocol->tx_head = (uint8_t)((protocol->tx_head + 1U) % TL_NEXTION_TX_CAPACITY);
    ++protocol->tx_count;
    return true;
}

bool tl_nextion_queue_text(TlNextionProtocol *protocol, const char *text) {
    return tl_nextion_queue_text_class(protocol, text, TL_NEXTION_TX_CLASS_OTHER);
}

const TlNextionTxCommand *tl_nextion_current_tx(const TlNextionProtocol *protocol) {
    return protocol->tx_count == 0U || protocol->tx_waiting_ack ? NULL :
           &protocol->tx[protocol->tx_tail];
}

void tl_nextion_mark_tx_started(TlNextionProtocol *protocol) {
    if (protocol->tx_count > 0U) {
        protocol->tx_waiting_ack = true;
    }
}

void tl_nextion_ack(TlNextionProtocol *protocol, bool accepted) {
    (void)accepted;
    if (!protocol->ack_quarantined && protocol->tx_waiting_ack &&
        protocol->tx_count > 0U) {
        protocol->tx_tail = (uint8_t)((protocol->tx_tail + 1U) % TL_NEXTION_TX_CAPACITY);
        --protocol->tx_count;
    }
    protocol->tx_waiting_ack = false;
}

void tl_nextion_drop_current_tx(TlNextionProtocol *protocol) {
    tl_nextion_ack(protocol, false);
}

void tl_nextion_cancel_tx(TlNextionProtocol *protocol) {
    protocol->tx_head = 0U;
    protocol->tx_tail = 0U;
    protocol->tx_count = 0U;
    protocol->tx_waiting_ack = false;
}

uint8_t tl_nextion_discard_queued_tx(TlNextionProtocol *protocol, uint8_t class_mask) {
    TlNextionTxCommand kept[TL_NEXTION_TX_CAPACITY];
    uint8_t kept_count = 0U;
    uint8_t discarded = 0U;
    uint8_t index;
    uint8_t count;
    if (protocol == NULL) return 0U;
    index = protocol->tx_tail;
    count = protocol->tx_count;
    for (uint8_t offset = 0U; offset < count; ++offset) {
        TlNextionTxCommand *command = &protocol->tx[index];
        bool current_waiting = offset == 0U && protocol->tx_waiting_ack;
        if (!current_waiting && (class_mask & TL_NEXTION_TX_CLASS_MASK(command->kind)) != 0U) {
            ++discarded;
        } else {
            kept[kept_count++] = *command;
        }
        index = (uint8_t)((index + 1U) % TL_NEXTION_TX_CAPACITY);
    }
    if (discarded != 0U) {
        for (uint8_t item = 0U; item < kept_count; ++item) protocol->tx[item] = kept[item];
        protocol->tx_tail = 0U;
        protocol->tx_head = (uint8_t)(kept_count % TL_NEXTION_TX_CAPACITY);
        protocol->tx_count = kept_count;
        protocol->tx_dropped += discarded;
    }
    return discarded;
}

bool tl_nextion_cancel_waiting_tx(TlNextionProtocol *protocol, uint8_t class_mask) {
    if (protocol == NULL || !protocol->tx_waiting_ack || protocol->tx_count == 0U ||
        (class_mask & TL_NEXTION_TX_CLASS_MASK(protocol->tx[protocol->tx_tail].kind)) == 0U) {
        return false;
    }
    tl_nextion_drop_current_tx(protocol);
    return true;
}

void tl_nextion_set_ack_quarantine(TlNextionProtocol *protocol, bool enabled) {
    if (protocol != NULL) protocol->ack_quarantined = enabled;
}

bool tl_nextion_ack_quarantined(const TlNextionProtocol *protocol) {
    return protocol != NULL && protocol->ack_quarantined;
}

bool tl_nextion_format_text(uint8_t *out, size_t capacity, const char *component,
                            const char *text, size_t *length) {
    int result = snprintf((char *)out, capacity, "%s.txt=\"%s\"", component, text);
    if (result < 0 || (size_t)result + 3U > capacity) {
        return false;
    }
    memset(out + result, 0xFF, 3U);
    *length = (size_t)result + 3U;
    return true;
}
