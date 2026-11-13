#ifndef TL_FLASH_STM32_H
#define TL_FLASH_STM32_H

#include "config_journal.h"

#include <stdbool.h>
#include <stdint.h>

enum {
    TL_FLASH_STM32_SECTOR6_ADDRESS = 0x08040000U,
    TL_FLASH_STM32_SECTOR7_ADDRESS = 0x08060000U,
    TL_FLASH_STM32_CONFIG_SECTOR_SIZE = 128U * 1024U
};

typedef struct {
    TlConfigFlash flash;
    uint32_t successful_programs;
    uint32_t failed_programs;
    uint32_t successful_erases;
    uint32_t failed_erases;
    uint32_t last_error;
    uint32_t total_program_us;
    uint32_t last_erase_us;
    bool writes_enabled;
    bool pvd_configured;
} TlFlashStm32;

void tl_flash_stm32_init(TlFlashStm32 *flash);
bool tl_flash_stm32_configure_power_monitor(TlFlashStm32 *flash);
bool tl_flash_stm32_authorize_writes(TlFlashStm32 *flash, bool safe_context);
void tl_flash_stm32_revoke_writes(TlFlashStm32 *flash);
bool tl_flash_stm32_writes_are_authorized(const TlFlashStm32 *flash);
const TlConfigFlash *tl_flash_stm32_backend(const TlFlashStm32 *flash);

#if TL_ENABLE_FLASH_DIAGNOSTICS
/* The erase-only diagnostic deliberately has no sector argument. */
bool tl_flash_stm32_sector7_bounds_valid(void);
bool tl_flash_stm32_erase_sector7_only(TlFlashStm32 *flash);
#endif

#endif
