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

static void tl_nextion_parse_text(TlNextionProtocol *protocol) {
    TlNextionEvent event = {0};
    const uint8_t *text = protocol->frame;
    uint16_t value;
    if (protocol->frame_length < 4U || memcmp(text, "TR,", 3U) != 0) {
        ++protocol->protocol_errors;
        return;
    }
    text += 3U;
    if (strcmp((const char *)protocol->frame, "TR,Q") == 0) {
        event.kind = TL_NEXTION_EVENT_QUERY;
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

static void tl_nextion_dispatch_binary(TlNextionProtocol *protocol) {
    TlNextionEvent event = {0};
    if (protocol->frame_length == 1U && protocol->frame[0] == 0x88U) {
        event.kind = TL_NEXTION_EVENT_READY;
    } else if (protocol->frame_length == 2U && protocol->frame[0] == 0x66U) {
        event.kind = TL_NEXTION_EVENT_PAGE;
        event.value = protocol->frame[1];
    } else if (protocol->frame_length == 1U && protocol->frame[0] == 0x01U) {
        event.kind = TL_NEXTION_EVENT_ACK;
        tl_nextion_ack(protocol, true);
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

bool tl_nextion_queue_text(TlNextionProtocol *protocol, const char *text) {
    TlNextionTxCommand *command;
    size_t length = strlen(text);
    if (length + 3U > TL_NEXTION_TX_COMMAND_CAPACITY ||
        protocol->tx_count >= TL_NEXTION_TX_CAPACITY) {
        ++protocol->tx_dropped;
        return false;
    }
    command = &protocol->tx[protocol->tx_head];
    memcpy(command->data, text, length);
    memset(command->data + length, 0xFF, 3U);
    command->length = (uint8_t)(length + 3U);
    protocol->tx_head = (uint8_t)((protocol->tx_head + 1U) % TL_NEXTION_TX_CAPACITY);
    ++protocol->tx_count;
    return true;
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
    if (protocol->tx_count > 0U) {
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
