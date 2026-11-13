#include "flash_stm32.h"
#include "microsecond_time.h"

#include <string.h>

#ifdef TL_TARGET_STM32
#include "stm32f4xx_hal.h"

static bool bounds(uint8_t sector, uint32_t offset, size_t length) {
    return sector < TL_CONFIG_JOURNAL_SECTOR_COUNT && (offset & 3U) == 0U &&
           (length & 3U) == 0U && length != 0U && offset <= TL_CONFIG_JOURNAL_SECTOR_SIZE &&
           length <= TL_CONFIG_JOURNAL_SECTOR_SIZE - offset;
}
static uint32_t address(uint8_t sector, uint32_t offset) {
    return (sector == 0U ? TL_FLASH_STM32_SECTOR6_ADDRESS : TL_FLASH_STM32_SECTOR7_ADDRESS) + offset;
}
static bool stm_read(void *context, uint8_t sector, uint32_t offset, uint8_t *destination, size_t length) {
    TlFlashStm32 *f = context;
    if (f == NULL || destination == NULL || sector >= 2U || offset > TL_CONFIG_JOURNAL_SECTOR_SIZE ||
        length > TL_CONFIG_JOURNAL_SECTOR_SIZE - offset) return false;
    memcpy(destination, (const void *)(uintptr_t)address(sector, offset), length); return true;
}
static bool write_allowed(TlFlashStm32 *f) {
    if (f == NULL || !f->writes_enabled || !f->pvd_configured ||
        __HAL_PWR_GET_FLAG(PWR_FLAG_PVDO) != RESET) {
        if (f != NULL) f->last_error = 0xE001U;
        return false;
    }
    return true;
}
static bool stm_program(void *context, uint8_t sector, uint32_t offset, const uint8_t *source, size_t length) {
    TlFlashStm32 *f = context; bool ok = false; uint32_t started_us = tl_microseconds_now();
    if (!bounds(sector, offset, length) || source == NULL || !write_allowed(f)) goto done;
    if (HAL_FLASH_Unlock() != HAL_OK) { f->last_error = HAL_FLASH_GetError(); goto done; }
    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_EOP | FLASH_FLAG_OPERR | FLASH_FLAG_WRPERR | FLASH_FLAG_PGAERR |
                           FLASH_FLAG_PGPERR | FLASH_FLAG_PGSERR);
    ok = true;
    for (size_t i = 0U; i < length; i += 4U) {
        uint32_t word = (uint32_t)source[i] | ((uint32_t)source[i + 1U] << 8U) |
                        ((uint32_t)source[i + 2U] << 16U) | ((uint32_t)source[i + 3U] << 24U);
        if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD, address(sector, offset + (uint32_t)i), word) != HAL_OK) {
            f->last_error = HAL_FLASH_GetError(); ok = false; break;
        }
    }
    if (ok) FLASH_FlushCaches();
    (void)HAL_FLASH_Lock();
done:
    if (f != NULL) f->total_program_us += tl_microseconds_elapsed(started_us, tl_microseconds_now());
    if (ok) ++f->successful_programs; else ++f->failed_programs;
    return ok;
}
static bool stm_erase(void *context, uint8_t sector) {
    TlFlashStm32 *f = context; FLASH_EraseInitTypeDef erase; uint32_t sector_error = 0U; bool ok = false;
    uint32_t started_us = tl_microseconds_now();
    if (sector >= 2U || !write_allowed(f)) goto done;
    memset(&erase, 0, sizeof(erase));
    erase.TypeErase = FLASH_TYPEERASE_SECTORS; erase.VoltageRange = FLASH_VOLTAGE_RANGE_3;
    erase.Sector = sector == 0U ? FLASH_SECTOR_6 : FLASH_SECTOR_7; erase.NbSectors = 1U;
    if (HAL_FLASH_Unlock() != HAL_OK) { f->last_error = HAL_FLASH_GetError(); goto done; }
    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_EOP | FLASH_FLAG_OPERR | FLASH_FLAG_WRPERR | FLASH_FLAG_PGAERR |
                           FLASH_FLAG_PGPERR | FLASH_FLAG_PGSERR);
    ok = HAL_FLASHEx_Erase(&erase, &sector_error) == HAL_OK;
    f->last_error = ok ? 0U : HAL_FLASH_GetError();
    if (ok) FLASH_FlushCaches();
    (void)HAL_FLASH_Lock();
done:
    if (f != NULL) f->last_erase_us = tl_microseconds_elapsed(started_us, tl_microseconds_now());
    if (ok) ++f->successful_erases; else ++f->failed_erases;
    return ok;
}
static uint32_t stm_error(void *context) { return ((TlFlashStm32 *)context)->last_error; }
#else
static bool unavailable_read(void *c, uint8_t s, uint32_t o, uint8_t *d, size_t n) { (void)c;(void)s;(void)o;(void)d;(void)n; return false; }
static bool unavailable_program(void *c, uint8_t s, uint32_t o, const uint8_t *d, size_t n) { (void)c;(void)s;(void)o;(void)d;(void)n; return false; }
static bool unavailable_erase(void *c, uint8_t s) { (void)c;(void)s; return false; }
static uint32_t unavailable_error(void *c) { (void)c; return 0U; }
#endif

void tl_flash_stm32_init(TlFlashStm32 *flash) {
    if (flash == NULL) return;
    memset(flash, 0, sizeof(*flash));
    flash->flash.context = flash;
#ifdef TL_TARGET_STM32
    flash->flash.read = stm_read; flash->flash.program = stm_program; flash->flash.erase_sector = stm_erase; flash->flash.last_error = stm_error;
#else
    flash->flash.read = unavailable_read; flash->flash.program = unavailable_program; flash->flash.erase_sector = unavailable_erase; flash->flash.last_error = unavailable_error;
#endif
}
bool tl_flash_stm32_configure_power_monitor(TlFlashStm32 *flash) {
#ifdef TL_TARGET_STM32
    PWR_PVDTypeDef configuration;
    if (flash == NULL) return false;
    memset(&configuration, 0, sizeof(configuration));
    /* Level 6 is nominally 2.8 V: it leaves margin above the 2.7 V
       minimum for word programming while remaining below the 3.25 V bench rail. */
    configuration.PVDLevel = PWR_PVDLEVEL_6;
    configuration.Mode = PWR_PVD_MODE_NORMAL;
    HAL_PWR_ConfigPVD(&configuration);
    HAL_PWR_EnablePVD();
    flash->pvd_configured = true;
    if (__HAL_PWR_GET_FLAG(PWR_FLAG_PVDO) != RESET) {
        flash->last_error = 0xE001U;
        return false;
    }
    return true;
#else
    (void)flash;
    return false;
#endif
}

bool tl_flash_stm32_authorize_writes(TlFlashStm32 *flash, bool safe_context) {
#ifdef TL_TARGET_STM32
    if (flash == NULL || !safe_context || !flash->pvd_configured ||
        __HAL_PWR_GET_FLAG(PWR_FLAG_PVDO) != RESET) {
        if (flash != NULL) flash->last_error = 0xE001U;
        return false;
    }
    flash->writes_enabled = true;
    return true;
#else
    (void)flash; (void)safe_context;
    return false;
#endif
}

void tl_flash_stm32_revoke_writes(TlFlashStm32 *flash) {
    if (flash != NULL) flash->writes_enabled = false;
}

bool tl_flash_stm32_writes_are_authorized(const TlFlashStm32 *flash) {
    return flash != NULL && flash->writes_enabled;
}
const TlConfigFlash *tl_flash_stm32_backend(const TlFlashStm32 *flash) { return flash == NULL ? NULL : &flash->flash; }

#if TL_ENABLE_FLASH_DIAGNOSTICS
bool tl_flash_stm32_sector7_bounds_valid(void) {
    return TL_FLASH_STM32_SECTOR7_ADDRESS == 0x08060000U &&
           (uint32_t)TL_FLASH_STM32_CONFIG_SECTOR_SIZE == (uint32_t)TL_CONFIG_JOURNAL_SECTOR_SIZE &&
           TL_FLASH_STM32_SECTOR7_ADDRESS + TL_FLASH_STM32_CONFIG_SECTOR_SIZE == 0x08080000U;
}

bool tl_flash_stm32_erase_sector7_only(TlFlashStm32 *flash) {
    if (flash == NULL || !tl_flash_stm32_sector7_bounds_valid()) return false;
    /* Backend index 1 is hard-mapped above to physical STM32 sector 7. */
    return flash->flash.erase_sector(flash->flash.context, 1U);
}
#endif
