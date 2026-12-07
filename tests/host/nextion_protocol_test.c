#include "nextion_protocol.h"

#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { printf("%d: %s\n", __LINE__, #x); return false; } } while (0)

static TlNextionEvent events[8];
static unsigned event_count;
static char service_line[48];
static unsigned service_line_count;

static void on_event(const TlNextionEvent *event, void *context) {
    (void)context;
    if (event_count < 8U) events[event_count++] = *event;
}

static void on_service_line(const char *line, void *context) {
    (void)context;
    ++service_line_count;
    (void)snprintf(service_line, sizeof(service_line), "%s", line);
}

static void feed(TlNextionProtocol *protocol, const uint8_t *data, size_t length) {
    for (size_t index = 0U; index < length; ++index) tl_nextion_rx_isr(protocol, data[index]);
    tl_nextion_poll(protocol);
}

static bool test_commands_and_fragments(void) {
    TlNextionProtocol protocol;
    static const uint8_t one[] = "TR,C,10\r";
    static const uint8_t two[] = "\nTR,O,1\r\nTR,Q\r\n";
    event_count = 0U;
    tl_nextion_init(&protocol, on_event, NULL);
    feed(&protocol, one, sizeof(one) - 1U);
    CHECK(event_count == 0U);
    feed(&protocol, two, sizeof(two) - 1U);
    CHECK(event_count == 3U && events[0].kind == TL_NEXTION_EVENT_COUNT &&
          events[0].value == 10U && events[1].kind == TL_NEXTION_EVENT_OUTPUT &&
          events[2].kind == TL_NEXTION_EVENT_QUERY);
    return true;
}

static bool test_service_lines_are_opt_in_and_complete(void) {
    TlNextionProtocol protocol;
    static const uint8_t partial[] = "UTC,ARM\r";
    static const uint8_t finish[] = "\nTR,Q\r\n";
    static const uint8_t set[] = "UTC,SET,2147483648,17\r\n";
    tl_nextion_init(&protocol, on_event, NULL);
    service_line_count = 0U;
    feed(&protocol, partial, sizeof(partial) - 1U);
    CHECK(service_line_count == 0U);
    feed(&protocol, finish, sizeof(finish) - 1U);
    CHECK(service_line_count == 0U && protocol.protocol_errors == 1U &&
          event_count >= 1U);
    tl_nextion_set_service_line_callback(&protocol, on_service_line, NULL);
    feed(&protocol, set, sizeof(set) - 1U);
    CHECK(service_line_count == 1U && strcmp(service_line, "UTC,SET,2147483648,17") == 0);
    {
        static const uint8_t time_event[] = "TR,T,2024,2,29,23,59,59\r\n";
        feed(&protocol, time_event, sizeof(time_event) - 1U);
    }
    CHECK(service_line_count == 1U);
    return true;
}

static bool test_binary_queue_and_overflow(void) {
    TlNextionProtocol protocol;
    const TlNextionTxCommand *command;
    uint8_t ready[] = {0x88U, 0xFFU, 0xFFU, 0xFFU};
    event_count = 0U;
    tl_nextion_init(&protocol, on_event, NULL);
    CHECK(tl_nextion_queue_text(&protocol, "mon.v1.txt=\"23.4\""));
    command = tl_nextion_current_tx(&protocol);
    CHECK(command != NULL && command->data[command->length - 1U] == 0xFFU);
    tl_nextion_mark_tx_started(&protocol);
    feed(&protocol, ready, sizeof(ready));
    CHECK(event_count == 1U && events[0].kind == TL_NEXTION_EVENT_READY);
    feed(&protocol, (const uint8_t[]){0x01U,0xFFU,0xFFU,0xFFU}, 4U);
    CHECK(protocol.tx_count == 0U);
    for (unsigned index = 0U; index < TL_NEXTION_RX_CAPACITY + 4U; ++index)
        tl_nextion_rx_isr(&protocol, 'X');
    CHECK(protocol.rx_overflows > 0U);
    return true;
}

static bool test_page_errors_and_bounded_queue(void) {
    TlNextionProtocol protocol;
    uint8_t page[] = {0x66U, 1U, 0xFFU, 0xFFU, 0xFFU};
    event_count = 0U;
    tl_nextion_init(&protocol, on_event, NULL);
    feed(&protocol, page, sizeof(page));
    CHECK(event_count == 1U && events[0].kind == TL_NEXTION_EVENT_PAGE &&
          events[0].value == 1U);
    feed(&protocol, (const uint8_t *)"TR,C,11\r\n", 9U);
    CHECK(protocol.protocol_errors == 1U && event_count == 1U);
    for (unsigned index = 0U; index < TL_NEXTION_TX_CAPACITY; ++index) {
        CHECK(tl_nextion_queue_text(&protocol, "cfg.age.val=0"));
    }
    CHECK(!tl_nextion_queue_text(&protocol, "cfg.age.val=0") && protocol.tx_dropped == 1U);
    tl_nextion_cancel_tx(&protocol);
    CHECK(protocol.tx_count == 0U && !protocol.tx_waiting_ack);
    return true;
}

static bool test_binary_results_are_classified_without_queue_side_effects(void) {
    TlNextionProtocol protocol;
    static const uint8_t documented_errors[] = {
        0x00U, 0x02U, 0x03U, 0x04U, 0x05U, 0x06U, 0x09U, 0x11U, 0x12U,
        0x1AU, 0x1BU, 0x1CU, 0x1DU, 0x1EU, 0x1FU, 0x20U, 0x23U
    };
    const uint8_t command_error_1a[] = {0x1AU, 0xFFU, 0xFFU, 0xFFU};
    const uint8_t command_error_00[] = {0x00U, 0xFFU, 0xFFU, 0xFFU};
    const uint8_t startup[] = {0x00U, 0x00U, 0x00U, 0xFFU, 0xFFU, 0xFFU};
    const uint8_t number[] = {0x71U, 1U, 0U, 0U, 0U, 0xFFU, 0xFFU, 0xFFU};
    const uint8_t text[] = {0x70U, 'O', 'K', 0xFFU, 0xFFU, 0xFFU};
    const uint8_t overflow[] = {0x24U, 0xFFU, 0xFFU, 0xFFU};
    const uint8_t unknown[] = {0x7FU, 0xFFU, 0xFFU, 0xFFU};
    event_count = 0U;
    for (size_t index = 0U; index < sizeof(documented_errors); ++index) {
        uint8_t response[] = {documented_errors[index], 0xFFU, 0xFFU, 0xFFU};
        tl_nextion_init(&protocol, on_event, NULL);
        event_count = 0U;
        feed(&protocol, response, sizeof(response));
        CHECK(event_count == 1U && events[0].kind == TL_NEXTION_EVENT_COMMAND_ERROR &&
              events[0].value == documented_errors[index] && protocol.protocol_errors == 0U);
    }
    tl_nextion_init(&protocol, on_event, NULL);
    event_count = 0U;
    CHECK(tl_nextion_queue_text(&protocol, "cfg.age.val=0"));
    tl_nextion_mark_tx_started(&protocol);
    feed(&protocol, command_error_1a, sizeof(command_error_1a));
    CHECK(event_count == 1U && events[0].kind == TL_NEXTION_EVENT_COMMAND_ERROR &&
          events[0].value == 0x1AU && protocol.tx_waiting_ack && protocol.tx_count == 1U);
    feed(&protocol, command_error_00, sizeof(command_error_00));
    CHECK(event_count == 2U && events[1].kind == TL_NEXTION_EVENT_COMMAND_ERROR &&
          events[1].value == 0x00U);
    feed(&protocol, startup, sizeof(startup));
    CHECK(event_count == 3U && events[2].kind == TL_NEXTION_EVENT_READY);
    feed(&protocol, number, sizeof(number));
    CHECK(event_count == 4U && events[3].kind == TL_NEXTION_EVENT_NUMBER_DATA);
    feed(&protocol, text, sizeof(text));
    CHECK(event_count == 5U && events[4].kind == TL_NEXTION_EVENT_TEXT_DATA);
    feed(&protocol, overflow, sizeof(overflow));
    CHECK(event_count == 6U && events[5].kind == TL_NEXTION_EVENT_SERIAL_BUFFER_OVERFLOW);
    feed(&protocol, unknown, sizeof(unknown));
    CHECK(protocol.protocol_errors == 1U && protocol.tx_waiting_ack && protocol.tx_count == 1U);
    feed(&protocol, (const uint8_t[]){0x1AU, 0xFFU, 0xFFU, 0x7FU}, 4U);
    CHECK(protocol.tx_waiting_ack && protocol.tx_count == 1U);
    return true;
}

static bool test_persistence_discards_only_disposable_traffic(void) {
    TlNextionProtocol protocol;
    const TlNextionTxCommand *command;
    uint8_t ack[] = {0x01U, 0xFFU, 0xFFU, 0xFFU};
    tl_nextion_init(&protocol, on_event, NULL);
    /* The first periodic command models a command whose bytes have already
       started.  It cannot be removed until the UART TC callback. */
    CHECK(tl_nextion_queue_text_class(&protocol, "mon.v1.txt=\"20.0\"",
                                      TL_NEXTION_TX_CLASS_PERIODIC));
    CHECK(tl_nextion_queue_text_class(&protocol, "mon.v2.txt=\"20.1\"",
                                      TL_NEXTION_TX_CLASS_PERIODIC));
    CHECK(tl_nextion_queue_text_class(&protocol, "cfg.sync_id.val=1",
                                      TL_NEXTION_TX_CLASS_SNAPSHOT));
    CHECK(tl_nextion_queue_text_class(&protocol, "cfg.bind_id.val=7",
                                      TL_NEXTION_TX_CLASS_BINDING));
    command = tl_nextion_current_tx(&protocol);
    CHECK(command != NULL && command->kind == TL_NEXTION_TX_CLASS_PERIODIC);
    tl_nextion_mark_tx_started(&protocol);
    CHECK(tl_nextion_discard_queued_tx(&protocol,
          TL_NEXTION_TX_CLASS_MASK(TL_NEXTION_TX_CLASS_PERIODIC) |
          TL_NEXTION_TX_CLASS_MASK(TL_NEXTION_TX_CLASS_SNAPSHOT)) == 2U);
    CHECK(protocol.tx_count == 2U && protocol.tx_waiting_ack);
    CHECK(!tl_nextion_cancel_waiting_tx(&protocol,
          TL_NEXTION_TX_CLASS_MASK(TL_NEXTION_TX_CLASS_BINDING)));
    /* After TC, the old periodic ACK is explicitly cancelled and quarantined.
       A late ACK must not consume the retained binding response. */
    CHECK(tl_nextion_cancel_waiting_tx(&protocol,
          TL_NEXTION_TX_CLASS_MASK(TL_NEXTION_TX_CLASS_PERIODIC)));
    CHECK(protocol.tx_count == 1U && !protocol.tx_waiting_ack);
    tl_nextion_set_ack_quarantine(&protocol, true);
    feed(&protocol, ack, sizeof(ack));
    CHECK(protocol.tx_count == 1U && !protocol.tx_waiting_ack);
    tl_nextion_set_ack_quarantine(&protocol, false);
    command = tl_nextion_current_tx(&protocol);
    CHECK(command != NULL && command->kind == TL_NEXTION_TX_CLASS_BINDING);
    tl_nextion_mark_tx_started(&protocol);
    feed(&protocol, ack, sizeof(ack));
    CHECK(protocol.tx_count == 0U && !protocol.tx_waiting_ack);
    return true;
}

static bool test_binding_commands(void) {
    TlNextionProtocol protocol;
    static const uint8_t assign[] = "TR,B,ASSIGN,7,10,280102030405069E\r\n";
    static const uint8_t remove[] = "TR,B,REMOVE,8,10\r\n";
    static const uint8_t invalid[] = "TR,B,ASSIGN,1,11,280102030405069E\r\n";
    static const uint8_t config[] = "TR,B,GETCFG,42\r\n";
    static const uint8_t sensors[] = "TR,B,GETSENSORS,43\r\n";
    event_count = 0U;
    tl_nextion_init(&protocol, on_event, NULL);
    feed(&protocol, assign, sizeof(assign) - 1U);
    CHECK(event_count == 1U && events[0].kind == TL_NEXTION_EVENT_BINDING &&
          events[0].binding_action == 3U && events[0].request_id == 7U &&
          events[0].channel == 10U && events[0].rom.bytes[0] == 0x28U);
    feed(&protocol, remove, sizeof(remove) - 1U);
    CHECK(event_count == 2U && events[1].binding_action == 5U);
    feed(&protocol, config, sizeof(config) - 1U);
    CHECK(event_count == 3U && events[2].binding_action == TL_NEXTION_BIND_GET_CONFIG &&
          events[2].request_id == 42U);
    feed(&protocol, sensors, sizeof(sensors) - 1U);
    CHECK(event_count == 4U && events[3].binding_action == TL_NEXTION_BIND_GET_SENSORS &&
          events[3].request_id == 43U);
    feed(&protocol, invalid, sizeof(invalid) - 1U);
    CHECK(protocol.protocol_errors > 0U);
    return true;
}

int main(void) {
    if (!test_commands_and_fragments() || !test_service_lines_are_opt_in_and_complete() || !test_binary_queue_and_overflow() ||
        !test_page_errors_and_bounded_queue() ||
        !test_persistence_discards_only_disposable_traffic() ||
        !test_binary_results_are_classified_without_queue_side_effects() ||
        !test_binding_commands()) return 1;
    puts("PASS nextion protocol");
    return 0;
}
