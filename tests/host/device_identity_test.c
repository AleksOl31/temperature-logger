#include "device_identity.h"

#include <assert.h>
#include <stdint.h>
#include <string.h>

static void test_known_vectors_and_luhn(void) {
    static const uint32_t uid_a[TL_DEVICE_IDENTITY_UID_WORD_COUNT] = {
        UINT32_C(0x00000001), UINT32_C(0x00000002), UINT32_C(0x00000003)};
    static const uint32_t uid_b[TL_DEVICE_IDENTITY_UID_WORD_COUNT] = {
        UINT32_C(0x12345678), UINT32_C(0x9ABCDEF0), UINT32_C(0x0BADF00D)};
    static const uint32_t uid_c[TL_DEVICE_IDENTITY_UID_WORD_COUNT] = {
        UINT32_C(0x11223344), UINT32_C(0x55667788), UINT32_C(0x99AABBCC)};
    char a[TL_DEVICE_IDENTITY_GALILEOSKY_ID_BUFFER_SIZE];
    char again[TL_DEVICE_IDENTITY_GALILEOSKY_ID_BUFFER_SIZE];
    char b[TL_DEVICE_IDENTITY_GALILEOSKY_ID_BUFFER_SIZE];
    char c[TL_DEVICE_IDENTITY_GALILEOSKY_ID_BUFFER_SIZE];

    assert(tl_device_identity_build_galileosky_id(uid_a, a));
    assert(strcmp(a, "137984906863577") == 0);
    assert(tl_device_identity_build_galileosky_id(uid_a, again));
    assert(strcmp(a, again) == 0);
    assert(tl_device_identity_build_galileosky_id(uid_b, b));
    assert(strcmp(b, "759694294628121") == 0);
    assert(tl_device_identity_build_galileosky_id(uid_c, c));
    assert(strcmp(c, "450913463247410") == 0);
    assert(strcmp(a, b) != 0 && strcmp(a, c) != 0 && strcmp(b, c) != 0);
    assert(tl_device_identity_is_valid_galileosky_id(a));
    assert(tl_device_identity_is_valid_galileosky_id(b));
    assert(tl_device_identity_is_valid_galileosky_id(c));
}

static void test_invalid_uids_and_buffer_bounds(void) {
    static const uint32_t zero[TL_DEVICE_IDENTITY_UID_WORD_COUNT] = {0U, 0U, 0U};
    static const uint32_t ones[TL_DEVICE_IDENTITY_UID_WORD_COUNT] = {
        UINT32_MAX, UINT32_MAX, UINT32_MAX};
    static const uint32_t uid[TL_DEVICE_IDENTITY_UID_WORD_COUNT] = {
        UINT32_C(0x10203040), UINT32_C(0x50607080), UINT32_C(0x90A0B0C0)};
    struct {
        char id[TL_DEVICE_IDENTITY_GALILEOSKY_ID_BUFFER_SIZE];
        uint32_t guard;
    } guarded = {{0}, UINT32_C(0xA55AA55A)};

    assert(!tl_device_identity_build_galileosky_id(zero, guarded.id));
    assert(guarded.id[0] == '\0');
    assert(!tl_device_identity_build_galileosky_id(ones, guarded.id));
    assert(guarded.id[0] == '\0');
    assert(tl_device_identity_build_galileosky_id(uid, guarded.id));
    assert(guarded.guard == UINT32_C(0xA55AA55A));
    assert(strlen(guarded.id) == TL_DEVICE_IDENTITY_GALILEOSKY_ID_DIGITS);
}

static void test_override_priority_and_validation(void) {
    static const uint32_t unavailable[TL_DEVICE_IDENTITY_UID_WORD_COUNT] = {0U, 0U, 0U};
    static const uint32_t uid[TL_DEVICE_IDENTITY_UID_WORD_COUNT] = {
        UINT32_C(0x00000001), UINT32_C(0x00000002), UINT32_C(0x00000003)};
    const char valid_override[] = "665478817306164";
    const char invalid_check[] = "665478817306165";
    const char too_short[] = "66547881730616";
    const char non_decimal[] = "66547881730616A";

    assert(tl_device_identity_is_valid_galileosky_id(valid_override));
    assert(!tl_device_identity_is_valid_galileosky_id(invalid_check));
    assert(!tl_device_identity_is_valid_galileosky_id(too_short));
    assert(!tl_device_identity_is_valid_galileosky_id(non_decimal));
    assert(tl_device_identity_initialize_from_uid(unavailable, valid_override));
    assert(tl_device_identity_is_ready());
    assert(strcmp(tl_device_identity_get(), valid_override) == 0);
    assert(!tl_device_identity_initialize_from_uid(uid, invalid_check));
    assert(!tl_device_identity_is_ready());
    assert(tl_device_identity_get() == NULL);
    assert(tl_device_identity_initialize_from_uid(uid, ""));
    assert(strcmp(tl_device_identity_get(), "137984906863577") == 0);
}

static void test_application_initializer_contract(void) {
    const bool initialized = tl_device_identity_init();

    if (initialized) {
        assert(tl_device_identity_is_ready());
        assert(tl_device_identity_is_valid_galileosky_id(
            tl_device_identity_get()));
    } else {
        assert(!tl_device_identity_is_ready());
        assert(tl_device_identity_get() == NULL);
    }
}

int main(void) {
    test_known_vectors_and_luhn();
    test_invalid_uids_and_buffer_bounds();
    test_override_priority_and_validation();
    test_application_initializer_contract();
    return 0;
}
