#ifndef TL_DEVICE_IDENTITY_H
#define TL_DEVICE_IDENTITY_H

#include <stdbool.h>
#include <stdint.h>

enum {
    TL_DEVICE_IDENTITY_UID_WORD_COUNT = 3U,
    TL_DEVICE_IDENTITY_GALILEOSKY_ID_DIGITS = 15U,
    TL_DEVICE_IDENTITY_GALILEOSKY_ID_BUFFER_SIZE =
        TL_DEVICE_IDENTITY_GALILEOSKY_ID_DIGITS + 1U
};

/* Kept in RAM so a future encoder and a debugger can read the single
   application identity without accessing hardware again. */
extern char tl_device_identity_galileosky_id[
    TL_DEVICE_IDENTITY_GALILEOSKY_ID_BUFFER_SIZE];

/* Builds a 15-digit Luhn-valid ID from the STM32's three UID words.  The
   all-zero and all-one UID patterns are unavailable. */
bool tl_device_identity_build_galileosky_id(
    const uint32_t uid_words[TL_DEVICE_IDENTITY_UID_WORD_COUNT],
    char output[TL_DEVICE_IDENTITY_GALILEOSKY_ID_BUFFER_SIZE]);

/* Verifies exactly fifteen decimal digits followed by a NUL terminator and a
   valid Luhn check digit. */
bool tl_device_identity_is_valid_galileosky_id(const char *id);

/* Chooses a validated nonempty override in preference to automatic UID
   derivation.  This is host-testable and does not read MCU registers. */
bool tl_device_identity_initialize_from_uid(
    const uint32_t uid_words[TL_DEVICE_IDENTITY_UID_WORD_COUNT],
    const char *override_id);

/* Reads the STM32F446 factory UID once and initializes the application ID.
   On host builds no UID is available; a configured override remains valid. */
bool tl_device_identity_init(void);
bool tl_device_identity_is_ready(void);
const char *tl_device_identity_get(void);

#endif /* TL_DEVICE_IDENTITY_H */
