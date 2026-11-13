#include "flash_diagnostic.h"

#include <string.h>

void tl_flash_diagnostic_gate_init(TlFlashDiagnosticGate *gate) {
    if (gate != NULL) memset(gate, 0, sizeof(*gate));
}

bool tl_flash_diagnostic_validate(const TlFlashDiagnosticMailbox *mailbox,
                                  TlChannelConfiguration *configuration,
                                  uint8_t *channel_index) {
    TlDs18b20Rom rom;
    size_t length = 0U;
    if (mailbox == NULL || configuration == NULL || channel_index == NULL ||
        mailbox->channel == 0U || mailbox->channel > TL_LOGICAL_CHANNEL_COUNT ||
        mailbox->enabled > 1U || mailbox->request_id == 0U ||
        mailbox->request_id > 65530U ||
        mailbox->arm_magic != TL_FLASH_DIAG_ARM_MAGIC ||
        mailbox->confirm_magic != TL_FLASH_DIAG_CONFIRM_MAGIC) return false;
    while (length < TL_CHANNEL_NAME_MAX_BYTES && mailbox->name[length] != 0U) ++length;
    if (mailbox->name[length] != 0U) return false;
    memcpy(rom.bytes, mailbox->rom, sizeof(rom.bytes));
    if (!tl_ds18b20_rom_is_valid(&rom)) return false;
    memset(configuration, 0, sizeof(*configuration));
    memcpy(configuration->name, mailbox->name, length);
    configuration->enabled = mailbox->enabled != 0U;
    configuration->assigned = true;
    configuration->rom = rom;
    *channel_index = (uint8_t)(mailbox->channel - 1U);
    return true;
}

bool tl_flash_diagnostic_start_pending(TlFlashDiagnosticGate *gate,
                                       const TlFlashDiagnosticMailbox *mailbox,
                                       bool feature_enabled,
                                       TlChannelConfiguration *configuration,
                                       uint8_t *channel_index,
                                       TlFlashDiagnosticResult *result) {
    if (result == NULL || gate == NULL || mailbox == NULL) return false;
    memset(result, 0, sizeof(*result));
    result->request_id = mailbox->request_id;
    if (mailbox->cancel_magic == TL_FLASH_DIAG_CANCEL_MAGIC) {
        result->state = TL_FLASH_DIAG_CANCELLED;
        return false;
    }
    if (gate->pending) {
        result->request_id = gate->last_request_id;
        result->state = TL_FLASH_DIAG_PENDING;
        result->result = TL_FLASH_DIAG_RESULT_NONE;
        return false;
    }
    if (!feature_enabled || gate->consumed ||
        !tl_flash_diagnostic_validate(mailbox, configuration, channel_index)) {
        result->state = TL_FLASH_DIAG_REJECTED;
        result->result = TL_FLASH_DIAG_RESULT_INVALID_REQUEST;
        return false;
    }
    gate->pending = true;
    gate->last_request_id = mailbox->request_id;
    result->state = TL_FLASH_DIAG_PENDING;
    return true;
}

bool tl_flash_diagnostic_begin_execute(TlFlashDiagnosticGate *gate,
                                       uint16_t request_id,
                                       TlFlashDiagnosticResult *result) {
    if (result == NULL || gate == NULL || gate->consumed || !gate->pending ||
        gate->last_request_id != request_id) {
        if (result != NULL) {
            result->state = TL_FLASH_DIAG_REJECTED;
            result->result = TL_FLASH_DIAG_RESULT_INVALID_REQUEST;
        }
        return false;
    }
    gate->pending = false;
    gate->consumed = true;
    result->request_id = request_id;
    result->state = TL_FLASH_DIAG_EXECUTING;
    result->result = TL_FLASH_DIAG_RESULT_NONE;
    return true;
}

void tl_flash_diagnostic_cancel_pending(TlFlashDiagnosticGate *gate,
                                        uint16_t request_id,
                                        TlFlashDiagnosticResult *result) {
    if (gate == NULL || result == NULL || gate->consumed || !gate->pending ||
        gate->last_request_id != request_id) return;
    gate->pending = false;
    result->request_id = request_id;
    result->state = TL_FLASH_DIAG_CANCELLED;
    result->result = TL_FLASH_DIAG_RESULT_NONE;
}

void tl_flash_diagnostic_timeout_pending(TlFlashDiagnosticGate *gate,
                                         uint16_t request_id,
                                         TlFlashDiagnosticResult *result) {
    if (gate == NULL || result == NULL || gate->consumed || !gate->pending ||
        gate->last_request_id != request_id) return;
    gate->pending = false;
    result->request_id = request_id;
    result->state = TL_FLASH_DIAG_FAILED;
    result->result = TL_FLASH_DIAG_RESULT_WAIT_TIMEOUT;
}

void tl_flash_diagnostic_finish(TlFlashDiagnosticGate *gate,
                                TlFlashDiagnosticResult *result, bool success,
                                uint32_t error) {
    if (gate != NULL) { gate->consumed = true; gate->pending = false; }
    if (result == NULL) return;
    result->state = success ? TL_FLASH_DIAG_SUCCESS : TL_FLASH_DIAG_FAILED;
    result->result = error;
}

bool tl_flash_diagnostic_request_claims_commit(const TlFlashDiagnosticMailbox *mailbox,
                                               TlFlashDiagnosticState state) {
    if (mailbox == NULL || mailbox->confirm_magic != TL_FLASH_DIAG_CONFIRM_MAGIC) return false;
    return state == TL_FLASH_DIAG_IDLE || tl_flash_diagnostic_is_active(state);
}

bool tl_flash_diagnostic_is_active(TlFlashDiagnosticState state) {
    return state == TL_FLASH_DIAG_PENDING || state == TL_FLASH_DIAG_EXECUTING;
}

#if TL_ENABLE_FLASH_DIAGNOSTICS
static bool erase_only_mailbox_is_valid(const TlEraseOnlyDiagnosticMailbox *mailbox) {
    return mailbox != NULL && mailbox->request_id != 0U && mailbox->request_id <= 65530U &&
           mailbox->arm_magic == TL_ERASE_ONLY_DIAG_ARM_MAGIC &&
           mailbox->confirm_magic == TL_ERASE_ONLY_DIAG_CONFIRM_MAGIC &&
           mailbox->cancel_magic == 0U;
}

void tl_erase_only_diagnostic_gate_init(TlEraseOnlyDiagnosticGate *gate) {
    if (gate != NULL) memset(gate, 0, sizeof(*gate));
}

bool tl_erase_only_diagnostic_start_pending(TlEraseOnlyDiagnosticGate *gate,
                                            const TlEraseOnlyDiagnosticMailbox *mailbox,
                                            bool feature_enabled,
                                            TlEraseOnlyDiagnosticResult *result) {
    if (gate == NULL || mailbox == NULL || result == NULL) return false;
    memset(result, 0, sizeof(*result));
    result->request_id = mailbox->request_id;
    if (!feature_enabled || gate->consumed || gate->pending ||
        (gate->seen_request && gate->last_request_id == mailbox->request_id) ||
        !erase_only_mailbox_is_valid(mailbox)) {
        result->state = TL_FLASH_DIAG_REJECTED;
        result->result = TL_FLASH_DIAG_RESULT_INVALID_REQUEST;
        return false;
    }
    gate->pending = true;
    gate->seen_request = true;
    gate->last_request_id = mailbox->request_id;
    result->state = TL_FLASH_DIAG_PENDING;
    return true;
}

bool tl_erase_only_diagnostic_begin_execute(TlEraseOnlyDiagnosticGate *gate,
                                            uint16_t request_id,
                                            TlEraseOnlyDiagnosticResult *result) {
    if (gate == NULL || result == NULL || gate->consumed || !gate->pending ||
        gate->last_request_id != request_id) return false;
    gate->pending = false;
    gate->consumed = true;
    result->state = TL_FLASH_DIAG_EXECUTING;
    result->request_id = request_id;
    result->result = TL_FLASH_DIAG_RESULT_NONE;
    return true;
}

void tl_erase_only_diagnostic_cancel_pending(TlEraseOnlyDiagnosticGate *gate,
                                             uint16_t request_id,
                                             TlEraseOnlyDiagnosticResult *result) {
    if (gate == NULL || result == NULL || !gate->pending || gate->last_request_id != request_id) return;
    gate->pending = false;
    gate->consumed = true;
    result->state = TL_FLASH_DIAG_CANCELLED;
    result->request_id = request_id;
}

void tl_erase_only_diagnostic_timeout_pending(TlEraseOnlyDiagnosticGate *gate,
                                              uint16_t request_id,
                                              TlEraseOnlyDiagnosticResult *result) {
    if (gate == NULL || result == NULL || !gate->pending || gate->last_request_id != request_id) return;
    gate->pending = false;
    gate->consumed = true;
    result->state = TL_FLASH_DIAG_FAILED;
    result->request_id = request_id;
    result->result = TL_FLASH_DIAG_RESULT_WAIT_TIMEOUT;
}

void tl_erase_only_diagnostic_finish(TlEraseOnlyDiagnosticGate *gate,
                                     TlEraseOnlyDiagnosticResult *result,
                                     TlFlashDiagnosticState terminal_state,
                                     uint32_t code) {
    if (gate != NULL) { gate->pending = false; gate->consumed = true; }
    if (result == NULL) return;
    result->state = terminal_state;
    result->result = code;
}

bool tl_erase_only_diagnostic_is_active(TlFlashDiagnosticState state) {
    return state == TL_FLASH_DIAG_PENDING || state == TL_FLASH_DIAG_EXECUTING;
}

static bool config_fill_mailbox_is_valid(const TlConfigFillDiagnosticMailbox *mailbox) {
    return mailbox != NULL && mailbox->request_id != 0U && mailbox->request_id <= 65530U &&
           mailbox->arm_magic == TL_FILL_DIAG_ARM_MAGIC &&
           mailbox->confirm_magic == TL_FILL_DIAG_CONFIRM_MAGIC && mailbox->cancel_magic == 0U;
}

void tl_config_fill_diagnostic_gate_init(TlConfigFillDiagnosticGate *gate) {
    if (gate != NULL) memset(gate, 0, sizeof(*gate));
}

bool tl_config_fill_diagnostic_start(TlConfigFillDiagnosticGate *gate,
                                     const TlConfigFillDiagnosticMailbox *mailbox,
                                     bool feature_enabled,
                                     TlConfigFillDiagnosticResult *result) {
    if (gate == NULL || mailbox == NULL || result == NULL) return false;
    memset(result, 0, sizeof(*result));
    result->request_id = mailbox->request_id;
    if (!feature_enabled || gate->consumed || gate->pending ||
        (gate->seen_request && gate->last_request_id == mailbox->request_id) ||
        !config_fill_mailbox_is_valid(mailbox)) {
        result->state = TL_FLASH_DIAG_REJECTED;
        result->result = TL_FLASH_DIAG_RESULT_INVALID_REQUEST;
        return false;
    }
    gate->consumed = true;
    gate->pending = true;
    gate->seen_request = true;
    gate->last_request_id = mailbox->request_id;
    result->state = TL_FLASH_DIAG_PENDING;
    return true;
}

bool tl_config_fill_diagnostic_matches(const TlConfigFillDiagnosticGate *gate,
                                       const TlConfigFillDiagnosticMailbox *mailbox,
                                       uint16_t request_id) {
    return gate != NULL && mailbox != NULL && gate->pending &&
           gate->last_request_id == request_id && config_fill_mailbox_is_valid(mailbox);
}

void tl_config_fill_diagnostic_finish(TlConfigFillDiagnosticGate *gate,
                                      TlConfigFillDiagnosticResult *result,
                                      TlFlashDiagnosticState terminal_state,
                                      uint32_t code) {
    if (gate != NULL) { gate->pending = false; gate->consumed = true; }
    if (result == NULL) return;
    result->state = terminal_state;
    result->result = code;
}

bool tl_config_fill_diagnostic_is_active(TlFlashDiagnosticState state) {
    return state == TL_FLASH_DIAG_PENDING || state == TL_FLASH_DIAG_EXECUTING;
}
#endif

void tl_preflight_diagnostic_gate_init(TlPreflightDiagnosticGate *gate) {
    if (gate != NULL) memset(gate, 0, sizeof(*gate));
}

bool tl_preflight_diagnostic_start(TlPreflightDiagnosticGate *gate,
                                   const TlPreflightDiagnosticRequest *request,
                                   bool feature_enabled,
                                   TlPreflightDiagnosticResult *result) {
    if (gate == NULL || request == NULL || result == NULL) return false;
    if (!feature_enabled || gate->pending || request->request_id == 0U ||
        request->arm_magic != TL_PREFLIGHT_DIAG_ARM_MAGIC ||
        request->confirm_magic != TL_PREFLIGHT_DIAG_CONFIRM_MAGIC ||
        request->cancel_magic != 0U || request->request_id == gate->last_request_id) {
        result->state = TL_PREFLIGHT_DIAG_REJECTED;
        result->result = TL_FLASH_DIAG_RESULT_INVALID_REQUEST;
        result->request_id = request->request_id;
        result->services_resumed = false;
        return false;
    }
    gate->pending = true;
    gate->last_request_id = request->request_id;
    result->state = TL_PREFLIGHT_DIAG_PENDING;
    result->result = TL_FLASH_DIAG_RESULT_NONE;
    result->request_id = request->request_id;
    result->services_resumed = false;
    return true;
}

void tl_preflight_diagnostic_finish(TlPreflightDiagnosticGate *gate,
                                    TlPreflightDiagnosticResult *result,
                                    TlPreflightDiagnosticState terminal_state,
                                    uint32_t code) {
    if (gate == NULL || result == NULL) return;
    gate->pending = false;
    result->state = terminal_state;
    result->result = code;
    result->services_resumed = true;
}
