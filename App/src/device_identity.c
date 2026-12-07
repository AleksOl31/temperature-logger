#include "device_identity.h"

#include <stddef.h>
#include <string.h>

enum {
    TL_DEVICE_IDENTITY_UID_BASE = 0x1FFF7A10UL,
    TL_DEVICE_IDENTITY_DECIMAL_PAYLOAD_DIGITS = 14U
};

#ifndef TL_GALILEOSKY_TERMINAL_ID
#define TL_GALILEOSKY_TERMINAL_ID ""
#endif

#define TL_DEVICE_IDENTITY_FNV_OFFSET_BASIS UINT64_C(14695981039346656037)
#define TL_DEVICE_IDENTITY_FNV_PRIME UINT64_C(1099511628211)
#define TL_DEVICE_IDENTITY_DECIMAL_MODULUS UINT64_C(100000000000000)

char tl_device_identity_galileosky_id[
    TL_DEVICE_IDENTITY_GALILEOSKY_ID_BUFFER_SIZE];

static bool device_identity_ready;

static bool uid_is_available(
    const uint32_t uid_words[TL_DEVICE_IDENTITY_UID_WORD_COUNT]) {
    bool all_zero = true;
    bool all_one = true;
    uint8_t index;

    if (uid_words == NULL) return false;
    for (index = 0U; index < TL_DEVICE_IDENTITY_UID_WORD_COUNT; ++index) {
        all_zero = all_zero && uid_words[index] == 0U;
        all_one = all_one && uid_words[index] == UINT32_MAX;
    }
    return !all_zero && !all_one;
}

static uint8_t luhn_check_digit(const char digits[
    TL_DEVICE_IDENTITY_DECIMAL_PAYLOAD_DIGITS]) {
    uint8_t sum = 0U;
    bool doubled = true;
    int8_t index;

    for (index = (int8_t)TL_DEVICE_IDENTITY_DECIMAL_PAYLOAD_DIGITS - 1;
         index >= 0;
         --index) {
        uint8_t digit = (uint8_t)(digits[index] - '0');
        if (doubled) {
            digit = (uint8_t)(digit * 2U);
            if (digit > 9U) digit = (uint8_t)(digit - 9U);
        }
        sum = (uint8_t)(sum + digit);
        doubled = !doubled;
    }
    return (uint8_t)((10U - (sum % 10U)) % 10U);
}

bool tl_device_identity_build_galileosky_id(
    const uint32_t uid_words[TL_DEVICE_IDENTITY_UID_WORD_COUNT],
    char output[TL_DEVICE_IDENTITY_GALILEOSKY_ID_BUFFER_SIZE]) {
    uint64_t hash = TL_DEVICE_IDENTITY_FNV_OFFSET_BASIS;
    uint64_t decimal_payload;
    uint8_t word_index;
    int8_t index;

    if (output == NULL) return false;
    output[0] = '\0';
    if (!uid_is_available(uid_words)) return false;

    /* Explicit byte serialization defines the FNV input independently of CPU
       endianness: word 0..2, each least-significant byte first. */
    for (word_index = 0U; word_index < TL_DEVICE_IDENTITY_UID_WORD_COUNT;
         ++word_index) {
        uint8_t shift;
        for (shift = 0U; shift < 32U; shift = (uint8_t)(shift + 8U)) {
            hash ^= (uint8_t)(uid_words[word_index] >> shift);
            hash *= TL_DEVICE_IDENTITY_FNV_PRIME;
        }
    }

    decimal_payload = hash % TL_DEVICE_IDENTITY_DECIMAL_MODULUS;
    for (index = (int8_t)TL_DEVICE_IDENTITY_DECIMAL_PAYLOAD_DIGITS - 1;
         index >= 0;
         --index) {
        output[index] = (char)('0' + (decimal_payload % 10U));
        decimal_payload /= 10U;
    }
    output[TL_DEVICE_IDENTITY_DECIMAL_PAYLOAD_DIGITS] =
        (char)('0' + luhn_check_digit(output));
    output[TL_DEVICE_IDENTITY_GALILEOSKY_ID_DIGITS] = '\0';
    return true;
}

bool tl_device_identity_is_valid_galileosky_id(const char *id) {
    uint8_t sum = 0U;
    bool doubled = false;
    int8_t index;

    if (id == NULL) return false;
    for (index = 0; index < (int8_t)TL_DEVICE_IDENTITY_GALILEOSKY_ID_DIGITS;
         ++index) {
        if (id[index] < '0' || id[index] > '9') return false;
    }
    if (id[TL_DEVICE_IDENTITY_GALILEOSKY_ID_DIGITS] != '\0') return false;

    for (index = (int8_t)TL_DEVICE_IDENTITY_GALILEOSKY_ID_DIGITS - 1;
         index >= 0;
         --index) {
        uint8_t digit = (uint8_t)(id[index] - '0');
        if (doubled) {
            digit = (uint8_t)(digit * 2U);
            if (digit > 9U) digit = (uint8_t)(digit - 9U);
        }
        sum = (uint8_t)(sum + digit);
        doubled = !doubled;
    }
    return sum % 10U == 0U;
}

bool tl_device_identity_initialize_from_uid(
    const uint32_t uid_words[TL_DEVICE_IDENTITY_UID_WORD_COUNT],
    const char *override_id) {
    device_identity_ready = false;
    tl_device_identity_galileosky_id[0] = '\0';

    if (override_id != NULL && override_id[0] != '\0') {
        if (!tl_device_identity_is_valid_galileosky_id(override_id)) return false;
        memcpy(tl_device_identity_galileosky_id, override_id,
               TL_DEVICE_IDENTITY_GALILEOSKY_ID_BUFFER_SIZE);
        device_identity_ready = true;
        return true;
    }

    device_identity_ready = tl_device_identity_build_galileosky_id(
        uid_words, tl_device_identity_galileosky_id);
    return device_identity_ready;
}

bool tl_device_identity_init(void) {
#ifdef TL_TARGET_STM32
    const volatile uint32_t *const factory_uid =
        (const volatile uint32_t *)(uintptr_t)TL_DEVICE_IDENTITY_UID_BASE;
    uint32_t uid_words[TL_DEVICE_IDENTITY_UID_WORD_COUNT];
    uint8_t index;

    for (index = 0U; index < TL_DEVICE_IDENTITY_UID_WORD_COUNT; ++index) {
        uid_words[index] = factory_uid[index];
    }
    return tl_device_identity_initialize_from_uid(uid_words,
                                                   TL_GALILEOSKY_TERMINAL_ID);
#else
    return tl_device_identity_initialize_from_uid(NULL,
                                                   TL_GALILEOSKY_TERMINAL_ID);
#endif
}

bool tl_device_identity_is_ready(void) { return device_identity_ready; }

const char *tl_device_identity_get(void) {
    return device_identity_ready ? tl_device_identity_galileosky_id : NULL;
}
