#include "hal_uart_mock.h"
#include "nextion_stm32.h"

#include "channel_model.h"

#include <assert.h>
#include <string.h>

typedef struct {
    TlDs18b20Service sensors;
    TlChannelModel channels;
} TestContext;

static void init_transport(TestContext *context) {
    memset(context, 0, sizeof(*context));
    tl_channel_model_init(&context->channels);
    tl_hal_mock_reset();
    tl_nextion_stm32_init(&context->sensors, NULL, &context->channels, 0U);
    assert(tl_hal_uart_mock.receive_calls == 1U);
    assert(tl_hal_uart_mock.rx_target != NULL);
}

static void deliver_ack(void) {
    static const uint8_t ack[] = {0x01U, 0xFFU, 0xFFU, 0xFFU};
    for (size_t index = 0U; index < sizeof(ack); ++index) {
        tl_hal_mock_deliver_byte(ack[index]);
    }
}

static void deliver_binary(const uint8_t *data, size_t length) {
    for (size_t index = 0U; index < length; ++index) {
        tl_hal_mock_deliver_byte(data[index]);
    }
}

static void deliver_text(const char *text) {
    while (*text != '\0') {
        tl_hal_mock_deliver_byte((uint8_t)*text++);
    }
}

static void test_normal_rx_rearms_one_byte(void) {
    TestContext context;
    init_transport(&context);
    tl_hal_mock_deliver_byte('X');
    assert(tl_hal_uart_mock.receive_calls == 2U);
    assert(tl_hal_uart_mock.rx_target != NULL);
    assert(tl_nextion_diagnostics.hal_uart_error_callbacks == 0U);
}

static void test_ore_rxne_clears_before_rearm(void) {
    TestContext context;
    init_transport(&context);
    tl_hal_mock_raise_ore(HAL_UART_ERROR_ORE, true);
    assert(tl_hal_mock_dispatch_pending_ore());
    assert(tl_nextion_diagnostics.hal_uart_error_callbacks == 1U);
    assert(tl_nextion_diagnostics.uart_ore_errors == 1U);
    assert(tl_hal_uart_mock.clear_ore_calls == 1U);
    assert(tl_hal_uart_mock.sr_reads == 1U && tl_hal_uart_mock.dr_reads == 1U);
    assert(!tl_hal_uart_mock.ore_pending);
    assert(tl_hal_uart_mock.abort_receive_calls == 0U);
    assert(tl_hal_uart_mock.rx_target != NULL);
}

static void test_ore_without_rxne_has_no_storm(void) {
    TestContext context;
    init_transport(&context);
    tl_hal_mock_raise_ore(HAL_UART_ERROR_ORE, false);
    assert(tl_hal_mock_dispatch_pending_ore());
    assert(!tl_hal_mock_dispatch_pending_ore());
    assert(tl_nextion_diagnostics.hal_uart_error_callbacks == 1U);
    assert(tl_hal_uart_mock.clear_ore_calls == 1U);
    assert(tl_hal_uart_mock.rx_target != NULL);
}

static void test_busy_recovery_defers_to_poll(void) {
    TestContext context;
    init_transport(&context);
    tl_hal_uart_mock.next_rx_status = HAL_BUSY;
    tl_hal_mock_raise_ore(HAL_UART_ERROR_ORE, false);
    assert(tl_hal_mock_dispatch_pending_ore());
    assert(tl_hal_uart_mock.receive_calls == 2U);
    assert(tl_hal_uart_mock.rx_target == NULL);
    assert(tl_nextion_diagnostics.hal_rx_start_errors == 0U);
    tl_hal_uart_mock.next_rx_status = HAL_OK;
    tl_nextion_stm32_poll(&context.sensors, 1U);
    assert(tl_hal_uart_mock.receive_calls == 3U);
    assert(tl_hal_uart_mock.rx_target != NULL);
}

static void test_error_recovery_is_accounted_and_not_recursive(void) {
    TestContext context;
    init_transport(&context);
    tl_hal_uart_mock.next_rx_status = HAL_ERROR;
    tl_hal_mock_raise_ore(HAL_UART_ERROR_ORE, false);
    assert(tl_hal_mock_dispatch_pending_ore());
    assert(tl_nextion_diagnostics.hal_uart_error_callbacks == 1U);
    assert(tl_nextion_diagnostics.hal_rx_start_errors == 1U);
    assert(!tl_hal_uart_mock.ore_pending);
    assert(tl_hal_uart_mock.rx_target == NULL);
    tl_hal_uart_mock.next_rx_status = HAL_OK;
    tl_nextion_stm32_poll(&context.sensors, 1U);
    assert(tl_hal_uart_mock.rx_target != NULL);
    assert(tl_nextion_diagnostics.hal_uart_error_callbacks == 1U);
}

static void test_rx_ore_keeps_active_tx_owned_by_tx_complete(void) {
    TestContext context;
    uint32_t transmit_calls;
    init_transport(&context);
    tl_nextion_stm32_poll(&context.sensors, 0U);
    assert(tl_hal_uart_mock.tx_active && tl_hal_uart_mock.transmit_calls == 1U);
    transmit_calls = tl_hal_uart_mock.transmit_calls;
    tl_hal_mock_raise_ore(HAL_UART_ERROR_ORE, false);
    assert(tl_hal_mock_dispatch_pending_ore());
    tl_nextion_stm32_poll(&context.sensors, 1U);
    assert(tl_hal_uart_mock.transmit_calls == transmit_calls);
    tl_hal_uart_mock.tx_active = false;
    tl_nextion_stm32_tx_complete();
    deliver_ack();
    tl_nextion_stm32_poll(&context.sensors, 2U);
    assert(tl_nextion_diagnostics.ack_received == 1U);
    assert(tl_hal_uart_mock.transmit_calls > transmit_calls);
}

static void test_ack_after_recovery_and_sequential_ore(void) {
    TestContext context;
    init_transport(&context);
    tl_nextion_stm32_poll(&context.sensors, 0U);
    assert(tl_hal_uart_mock.tx_active);
    tl_hal_uart_mock.tx_active = false;
    tl_nextion_stm32_tx_complete();
    tl_hal_mock_raise_ore(HAL_UART_ERROR_ORE | HAL_UART_ERROR_FE, true);
    assert(tl_hal_mock_dispatch_pending_ore());
    deliver_ack();
    tl_nextion_stm32_poll(&context.sensors, 1U);
    assert(tl_nextion_diagnostics.ack_received == 1U);
    assert(tl_nextion_diagnostics.uart_ore_errors == 1U);
    assert(tl_nextion_diagnostics.uart_fe_errors == 1U);
    tl_hal_mock_raise_ore(HAL_UART_ERROR_ORE | HAL_UART_ERROR_NE | HAL_UART_ERROR_PE,
                          false);
    assert(tl_hal_mock_dispatch_pending_ore());
    assert(tl_nextion_diagnostics.hal_uart_error_callbacks == 2U);
    assert(tl_nextion_diagnostics.uart_ore_errors == 2U);
    assert(tl_nextion_diagnostics.uart_ne_errors == 1U);
    assert(tl_nextion_diagnostics.uart_pe_errors == 1U);
    assert(tl_hal_uart_mock.clear_ore_calls == 2U);
    assert(tl_nextion_diagnostics.ack_capture_count >= 2U);
}

static void test_snapshot_requests_keep_their_transport_semantics(void) {
    TestContext context;
    init_transport(&context);
    deliver_text("TR,B,GETCFG,17\r\n");
    tl_nextion_stm32_poll(&context.sensors, 0U);
    assert(tl_nextion_diagnostics.snapshot_requests == 1U);
    assert(tl_hal_uart_mock.transmit_calls == 1U);
    assert(memcmp(tl_hal_uart_mock.last_tx, "cfg.sync_id.val=17", 18U) == 0);

    init_transport(&context);
    deliver_text("TR,B,GETSENSORS,18\r\n");
    tl_nextion_stm32_poll(&context.sensors, 0U);
    assert(tl_nextion_diagnostics.snapshot_requests == 1U);
    assert(tl_hal_uart_mock.transmit_calls == 1U);
    assert(memcmp(tl_hal_uart_mock.last_tx, "cfg.sync_id.val=18", 18U) == 0);
}

static void finish_active_tx(void) {
    assert(tl_hal_uart_mock.tx_active);
    tl_hal_uart_mock.tx_active = false;
    tl_nextion_stm32_tx_complete();
}

static void test_remote_command_error_closes_only_current_command(void) {
    TestContext context;
    static const uint8_t error[] = {0x1AU, 0xFFU, 0xFFU, 0xFFU};
    uint32_t tx_before;
    init_transport(&context);
    tl_nextion_stm32_poll(&context.sensors, 0U);
    finish_active_tx();
    tx_before = tl_hal_uart_mock.transmit_calls;
    deliver_binary(error, sizeof(error));
    tl_nextion_stm32_poll(&context.sensors, 1U);
    assert(tl_nextion_diagnostics.remote_command_errors == 1U);
    assert(tl_nextion_diagnostics.last_remote_command_error == 0x1AU);
    assert(tl_nextion_diagnostics.last_remote_command_error_class == TL_NEXTION_TX_CLASS_PERIODIC);
    assert(tl_nextion_diagnostics.ack_received == 0U &&
           tl_nextion_diagnostics.ack_timeouts == 0U &&
           tl_nextion_diagnostics.invalid_frames == 0U);
    assert(tl_hal_uart_mock.transmit_calls == tx_before + 1U);
    finish_active_tx();
    deliver_ack();
    tl_nextion_stm32_poll(&context.sensors, 2U);
    assert(tl_nextion_diagnostics.ack_received == 1U);
}

static void test_remote_error_without_waiting_command_is_orphan(void) {
    TestContext context;
    static const uint8_t error[] = {0x00U, 0xFFU, 0xFFU, 0xFFU};
    init_transport(&context);
    deliver_binary(error, sizeof(error));
    tl_nextion_stm32_poll(&context.sensors, 1U);
    assert(tl_nextion_diagnostics.remote_command_errors == 0U);
    assert(tl_nextion_diagnostics.remote_command_error_orphans == 1U);
    assert(tl_nextion_diagnostics.ack_timeouts == 0U);
}

static void test_remote_error_after_timeout_can_match_next_command(void) {
    TestContext context;
    static const uint8_t error[] = {0x00U, 0xFFU, 0xFFU, 0xFFU};
    init_transport(&context);
    tl_nextion_stm32_poll(&context.sensors, 0U);
    finish_active_tx();
    /* Expire the first command before a Nextion result is delivered.  A
       subsequent queued command can already be waiting: Nextion carries no
       sequence, so the late result is necessarily attributed to that current
       command.  The historical timeout must remain recorded. */
    tl_nextion_stm32_poll(&context.sensors, 501U);
    assert(tl_nextion_diagnostics.ack_timeouts == 1U);
    deliver_binary(error, sizeof(error));
    tl_nextion_stm32_poll(&context.sensors, 502U);
    assert(tl_nextion_diagnostics.remote_command_errors == 1U);
    assert(tl_nextion_diagnostics.remote_command_error_orphans == 0U);
    assert(tl_nextion_diagnostics.ack_timeouts == 1U);
}

static void test_snapshot_remote_error_aborts_without_timeout(void) {
    TestContext context;
    static const uint8_t error[] = {0x1AU, 0xFFU, 0xFFU, 0xFFU};
    init_transport(&context);
    deliver_text("TR,B,GETCFG,17\r\n");
    tl_nextion_stm32_poll(&context.sensors, 0U);
    finish_active_tx();
    deliver_binary(error, sizeof(error));
    tl_nextion_stm32_poll(&context.sensors, 1U);
    assert(tl_nextion_diagnostics.remote_command_errors == 1U);
    assert(tl_nextion_diagnostics.snapshot_aborted == 1U);
    assert(tl_nextion_diagnostics.snapshot_abort_remote_command_error == 1U);
    assert(tl_nextion_diagnostics.last_snapshot_abort_reason ==
           TL_NEXTION_SNAPSHOT_ABORT_REMOTE_COMMAND_ERROR);
    assert(tl_nextion_diagnostics.ack_timeouts == 0U);
    deliver_text("TR,B,GETSENSORS,18\r\n");
    tl_nextion_stm32_poll(&context.sensors, 2U);
    assert(tl_nextion_diagnostics.snapshot_requests == 2U);
}

static bool last_tx_starts_with(const char *prefix) {
    size_t length = strlen(prefix);
    return tl_hal_uart_mock.last_tx_size >= length &&
           memcmp(tl_hal_uart_mock.last_tx, prefix, length) == 0;
}

static void test_clock_presentation_is_read_only_monitor_and_clock_scoped_and_coherent(void) {
    TestContext context;
    TlRtcCalendar calendar = {2028U, 2U, 29U, 4U, 23U, 59U, 58U};
    static const uint8_t monitor_page[] = {0x66U, 0x01U, 0xFFU, 0xFFU, 0xFFU};
    bool date_seen = false;
    bool trust_seen = false;
    bool status_seen = false;
    bool commit_seen = false;

    init_transport(&context);
    /* Only the monitor and clock pages opt in to periodic RTC presentation. */
    tl_nextion_stm32_publish_utc_clock(&calendar, TL_RTC_TRUST_TRUSTED, true, 0U);
    deliver_binary(monitor_page, sizeof(monitor_page));
    tl_nextion_stm32_poll(&context.sensors, 0U);
    tl_nextion_stm32_publish_utc_clock(&calendar, TL_RTC_TRUST_TRUSTED, true, 0U);

    for (uint32_t now_ms = 1U; now_ms < 100U && !commit_seen; ++now_ms) {
        if (tl_hal_uart_mock.tx_active) {
            date_seen = date_seen || last_tx_starts_with("clock.utcdatein.txt=\"29.02.2028 23:59:58 UTC\"");
            trust_seen = trust_seen || last_tx_starts_with("clock.utctrustin.txt=\"TRUSTED\"");
            status_seen = status_seen || last_tx_starts_with("clock.utcstatusi.txt=\"UTC trusted\"");
            commit_seen = commit_seen || last_tx_starts_with("clock.utcseq.val=1");
            finish_active_tx();
            deliver_ack();
        }
        tl_nextion_stm32_poll(&context.sensors, now_ms);
    }
    assert(date_seen && trust_seen && status_seen && commit_seen);
    /* A second call before one second elapsed must not create another frame. */
    tl_nextion_stm32_publish_utc_clock(&calendar, TL_RTC_TRUST_TRUSTED, true, 500U);
    for (uint32_t now_ms = 100U; now_ms < 600U; ++now_ms) {
        if (tl_hal_uart_mock.tx_active) {
            assert(!last_tx_starts_with("clock.utcseq.val=2"));
            finish_active_tx();
            deliver_ack();
        }
        tl_nextion_stm32_poll(&context.sensors, now_ms);
    }
}

int main(void) {
    test_normal_rx_rearms_one_byte();
    test_ore_rxne_clears_before_rearm();
    test_ore_without_rxne_has_no_storm();
    test_busy_recovery_defers_to_poll();
    test_error_recovery_is_accounted_and_not_recursive();
    test_rx_ore_keeps_active_tx_owned_by_tx_complete();
    test_ack_after_recovery_and_sequential_ore();
    test_snapshot_requests_keep_their_transport_semantics();
    test_remote_command_error_closes_only_current_command();
    test_remote_error_without_waiting_command_is_orphan();
    test_remote_error_after_timeout_can_match_next_command();
    test_snapshot_remote_error_aborts_without_timeout();
    test_clock_presentation_is_read_only_monitor_and_clock_scoped_and_coherent();
    return 0;
}
