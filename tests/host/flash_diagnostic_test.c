#include "flash_diagnostic.h"

#include <assert.h>
#include <string.h>

static TlFlashDiagnosticMailbox valid_mailbox(void) {
    TlFlashDiagnosticMailbox mailbox = {0};
    TlDs18b20Rom rom = {{0x28U, 1U, 2U, 3U, 4U, 5U, 6U, 0U}};
    rom.bytes[7] = tl_ds18b20_crc8(rom.bytes, 7U);
    mailbox.arm_magic = TL_FLASH_DIAG_ARM_MAGIC;
    mailbox.confirm_magic = TL_FLASH_DIAG_CONFIRM_MAGIC;
    mailbox.request_id = 100U;
    mailbox.channel = 3U;
    mailbox.enabled = 1U;
    memcpy(mailbox.rom, rom.bytes, sizeof(rom.bytes));
    memcpy(mailbox.name, "TEST", 5U);
    return mailbox;
}

static TlPreflightDiagnosticRequest valid_preflight(uint16_t request_id) {
    TlPreflightDiagnosticRequest request = {0};
    request.arm_magic = TL_PREFLIGHT_DIAG_ARM_MAGIC;
    request.confirm_magic = TL_PREFLIGHT_DIAG_CONFIRM_MAGIC;
    request.request_id = request_id;
    return request;
}

int main(void) {
    TlFlashDiagnosticGate gate;
    TlFlashDiagnosticMailbox mailbox = valid_mailbox();
    TlFlashDiagnosticResult result;
    TlChannelConfiguration configuration;
    uint8_t channel = 0U;
    tl_flash_diagnostic_gate_init(&gate);
    assert(!tl_flash_diagnostic_start_pending(&gate, &mailbox, false, &configuration,
                                              &channel, &result));
    assert(result.state == TL_FLASH_DIAG_REJECTED && !gate.consumed);
    /* A valid request is PENDING until all external safety gates are ready. */
    assert(tl_flash_diagnostic_start_pending(&gate, &mailbox, true, &configuration,
                                             &channel, &result));
    assert(result.state == TL_FLASH_DIAG_PENDING && !gate.consumed && gate.pending &&
           channel == 2U && configuration.assigned && configuration.enabled);
    /* Re-polling a busy system cannot spend the one permitted save. */
    assert(!tl_flash_diagnostic_start_pending(&gate, &mailbox, true, &configuration,
                                              &channel, &result));
    assert(!gate.consumed);
    assert(tl_flash_diagnostic_begin_execute(&gate, mailbox.request_id, &result));
    assert(result.state == TL_FLASH_DIAG_EXECUTING && gate.consumed && !gate.pending);
    assert(!tl_flash_diagnostic_begin_execute(&gate, mailbox.request_id, &result));

    /* A preparation timeout or operator cancel is not a Flash failure and
       does not consume permission for a later valid diagnostic request. */
    tl_flash_diagnostic_gate_init(&gate);
    mailbox = valid_mailbox();
    assert(tl_flash_diagnostic_start_pending(&gate, &mailbox, true, &configuration,
                                             &channel, &result));
    tl_flash_diagnostic_timeout_pending(&gate, mailbox.request_id, &result);
    assert(result.state == TL_FLASH_DIAG_FAILED &&
           result.result == TL_FLASH_DIAG_RESULT_WAIT_TIMEOUT && !gate.consumed);
    assert(tl_flash_diagnostic_start_pending(&gate, &mailbox, true, &configuration,
                                             &channel, &result));
    tl_flash_diagnostic_cancel_pending(&gate, mailbox.request_id, &result);
    assert(result.state == TL_FLASH_DIAG_CANCELLED && !gate.consumed);

    tl_flash_diagnostic_gate_init(&gate);
    mailbox.confirm_magic = 0U;
    assert(!tl_flash_diagnostic_start_pending(&gate, &mailbox, true, &configuration,
                                              &channel, &result));
    mailbox = valid_mailbox();
    mailbox.cancel_magic = TL_FLASH_DIAG_CANCEL_MAGIC;
    /* A cancellation is interpreted by the app before it starts PENDING. */
    assert(!tl_flash_diagnostic_start_pending(&gate, &mailbox, true, &configuration,
                                              &channel, &result));
    assert(result.state == TL_FLASH_DIAG_CANCELLED && !gate.consumed && !gate.pending);

    /* A preflight and a confirmed real COMMIT are mutually exclusive only
       while the latter can still execute.  A terminal old mailbox must not
       poison a later preflight request. */
    mailbox = valid_mailbox();
    assert(tl_flash_diagnostic_request_claims_commit(&mailbox, TL_FLASH_DIAG_IDLE));
    assert(tl_flash_diagnostic_request_claims_commit(&mailbox, TL_FLASH_DIAG_PENDING));
    assert(tl_flash_diagnostic_request_claims_commit(&mailbox, TL_FLASH_DIAG_EXECUTING));
    assert(!tl_flash_diagnostic_request_claims_commit(&mailbox, TL_FLASH_DIAG_SUCCESS));
    assert(!tl_flash_diagnostic_request_claims_commit(&mailbox, TL_FLASH_DIAG_FAILED));
    assert(!tl_flash_diagnostic_request_claims_commit(&mailbox, TL_FLASH_DIAG_REJECTED));
    mailbox.confirm_magic = 0U;
    assert(!tl_flash_diagnostic_request_claims_commit(&mailbox, TL_FLASH_DIAG_IDLE));

    /* Preflight has an independent gate: it never reaches the Flash gate or
       receives a configuration payload that could call ChannelService. */
    {
        TlPreflightDiagnosticGate preflight;
        TlPreflightDiagnosticRequest request = valid_preflight(701U);
        TlPreflightDiagnosticResult preflight_result = {0};
        TlFlashDiagnosticGate flash_gate;
        TlFlashDiagnosticResult flash_result = {0};
        /* Reset/default state is inert: there is no payload that could name
           a channel or call persistence. */
        assert(sizeof(request) <= 16U);
        assert(preflight_result.state == TL_PREFLIGHT_DIAG_IDLE);
        tl_preflight_diagnostic_gate_init(&preflight);
        tl_flash_diagnostic_gate_init(&flash_gate);
        assert(!tl_preflight_diagnostic_start(&preflight, &request, false,
                                              &preflight_result));
        assert(preflight_result.state == TL_PREFLIGHT_DIAG_REJECTED);
        assert(tl_preflight_diagnostic_start(&preflight, &request, true,
                                             &preflight_result));
        assert(preflight_result.state == TL_PREFLIGHT_DIAG_PENDING && preflight.pending);
        assert(!flash_gate.pending && !flash_gate.consumed);
        tl_preflight_diagnostic_finish(&preflight, &preflight_result,
                                       TL_PREFLIGHT_DIAG_READY,
                                       TL_FLASH_DIAG_RESULT_NONE);
        assert(preflight_result.state == TL_PREFLIGHT_DIAG_READY &&
               preflight_result.services_resumed && !preflight.pending);
        /* The same request cannot replay after READY. */
        assert(!tl_preflight_diagnostic_start(&preflight, &request, true,
                                              &preflight_result));
        request = valid_preflight(702U);
        assert(tl_preflight_diagnostic_start(&preflight, &request, true,
                                             &preflight_result));
        tl_preflight_diagnostic_finish(&preflight, &preflight_result,
                                       TL_PREFLIGHT_DIAG_TIMEOUT,
                                       TL_FLASH_DIAG_RESULT_WAIT_TIMEOUT);
        assert(preflight_result.state == TL_PREFLIGHT_DIAG_TIMEOUT &&
               preflight_result.services_resumed && !flash_gate.consumed);

        /* Cancel is terminal and resumes services, but still does not consume
           the real COMMIT gate.  A fresh ID is permitted afterwards. */
        request = valid_preflight(703U);
        assert(tl_preflight_diagnostic_start(&preflight, &request, true,
                                             &preflight_result));
        tl_preflight_diagnostic_finish(&preflight, &preflight_result,
                                       TL_PREFLIGHT_DIAG_CANCELLED,
                                       TL_FLASH_DIAG_RESULT_NONE);
        assert(preflight_result.services_resumed && !preflight.pending &&
               !flash_gate.consumed);

        /* The gates are intentionally independent.  An already terminal
           real COMMIT does not look like a concurrent conflict; a pending
           one does. */
        flash_result.state = TL_FLASH_DIAG_PENDING;
        mailbox = valid_mailbox();
        assert(tl_flash_diagnostic_is_active(flash_result.state));
        assert(tl_flash_diagnostic_request_claims_commit(&mailbox, flash_result.state));
        flash_result.state = TL_FLASH_DIAG_SUCCESS;
        assert(!tl_flash_diagnostic_is_active(flash_result.state));
        assert(!tl_flash_diagnostic_request_claims_commit(&mailbox, flash_result.state));
    }
    return 0;
}
