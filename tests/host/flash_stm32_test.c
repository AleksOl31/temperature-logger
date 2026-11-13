#include "flash_stm32.h"

#include <assert.h>
#include <stdint.h>

int main(void) {
    TlFlashStm32 flash;
    const TlConfigFlash *backend;
    uint8_t word[4] = {0U, 0U, 0U, 0U};

    tl_flash_stm32_init(&flash);
    backend = tl_flash_stm32_backend(&flash);
    assert(backend != NULL);
    assert(!tl_flash_stm32_writes_are_authorized(&flash));
    /* Host backend is deliberately unavailable: it must never emulate a
       physical write authorization or address sectors outside 6/7. */
    assert(!tl_flash_stm32_configure_power_monitor(&flash));
    assert(!tl_flash_stm32_authorize_writes(&flash, true));
    assert(!backend->program(backend->context, 0U, 0U, word, sizeof(word)));
    assert(!backend->program(backend->context, 2U, 0U, word, sizeof(word)));
    assert(!backend->erase_sector(backend->context, 0U));
    assert(!backend->erase_sector(backend->context, 2U));
#if TL_ENABLE_FLASH_DIAGNOSTICS
    assert(tl_flash_stm32_sector7_bounds_valid());
    /* The host backend cannot erase, but the erase-only API has no caller
       supplied sector and therefore cannot select sector 6. */
    assert(!tl_flash_stm32_erase_sector7_only(&flash));
    assert(flash.successful_erases == 0U && flash.failed_erases == 0U);
#endif
    tl_flash_stm32_revoke_writes(&flash);
    assert(!tl_flash_stm32_writes_are_authorized(&flash));
    return 0;
}
