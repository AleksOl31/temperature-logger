#ifndef TL_CONFIG_JOURNAL_H
#define TL_CONFIG_JOURNAL_H

#include "channel_model.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifndef TL_ENABLE_FLASH_DIAGNOSTICS
#define TL_ENABLE_FLASH_DIAGNOSTICS 0
#endif

enum {
    TL_CONFIG_JOURNAL_SECTOR_SIZE = 128U * 1024U,
    TL_CONFIG_JOURNAL_SECTOR_COUNT = 2U,
    TL_CONFIG_JOURNAL_RECORD_SIZE = 320U,
    TL_CONFIG_JOURNAL_RECORD_CAPACITY =
        TL_CONFIG_JOURNAL_SECTOR_SIZE / TL_CONFIG_JOURNAL_RECORD_SIZE,
    TL_CONFIG_JOURNAL_FORMAT_VERSION = 1U
};

typedef enum {
    TL_CONFIG_JOURNAL_OK,
    TL_CONFIG_JOURNAL_EMPTY,
    TL_CONFIG_JOURNAL_CORRUPT,
    TL_CONFIG_JOURNAL_AMBIGUOUS,
    TL_CONFIG_JOURNAL_INVALID_ARGUMENT,
    TL_CONFIG_JOURNAL_IO_ERROR,
    TL_CONFIG_JOURNAL_VERIFY_ERROR,
    TL_CONFIG_JOURNAL_INVALID_CONFIGURATION,
    /* Diagnostic-only append reached its explicit no-rollover boundary. */
    TL_CONFIG_JOURNAL_DIAGNOSTIC_LIMIT
} TlConfigJournalStatus;

typedef struct {
    void *context;
    bool (*read)(void *context, uint8_t sector, uint32_t offset,
                 uint8_t *destination, size_t length);
    bool (*program)(void *context, uint8_t sector, uint32_t offset,
                    const uint8_t *source, size_t length);
    bool (*erase_sector)(void *context, uint8_t sector);
    uint32_t (*last_error)(void *context);
} TlConfigFlash;

typedef struct {
    TlConfigFlash flash;
    bool initialized;
#if TL_ENABLE_FLASH_DIAGNOSTICS
    uint32_t (*timing_now_us)(void *context);
    void *timing_context;
    struct TlConfigJournalTiming *timing;
#endif
} TlConfigJournal;

#if TL_ENABLE_FLASH_DIAGNOSTICS
/* Times are deliberately observational: the journal uses them only in a
 * diagnostics-enabled image and never makes a persistence decision from one. */
typedef struct TlConfigJournalTiming {
    uint32_t erase_spare_us;
    uint32_t program_cfg_us;
    uint32_t verify_cfg_us;
    uint32_t erase_old_us;
    bool rollover;
} TlConfigJournalTiming;

void tl_config_journal_set_timing_source(TlConfigJournal *journal,
                                         uint32_t (*now_us)(void *context),
                                         void *context,
                                         TlConfigJournalTiming *timing);
#endif

typedef struct {
    TlConfigJournalStatus status;
    uint32_t generation;
    uint16_t valid_records;
    uint16_t corrupt_records;
    uint16_t occupied_records;
    uint8_t active_sector;
    uint16_t next_slot;
    bool maintenance_pending;
    uint32_t flash_error;
} TlConfigJournalDiagnostics;

bool tl_config_journal_init(TlConfigJournal *journal, const TlConfigFlash *flash);
TlConfigJournalStatus tl_config_journal_load(TlConfigJournal *journal,
                                              TlChannelConfiguration configuration[TL_LOGICAL_CHANNEL_COUNT],
                                              TlConfigJournalDiagnostics *diagnostics);
TlConfigJournalStatus tl_config_journal_save(TlConfigJournal *journal,
                                              const TlChannelConfiguration configuration[TL_LOGICAL_CHANNEL_COUNT],
                                              TlConfigJournalDiagnostics *diagnostics);
#if TL_ENABLE_FLASH_DIAGNOSTICS
/* Append an unchanged, already-valid payload only to a free slot of physical
 * sector 6.  It never erases a sector and never invokes the rollover branch. */
TlConfigJournalStatus tl_config_journal_diagnostic_append_sector6(
    TlConfigJournal *journal,
    const TlChannelConfiguration configuration[TL_LOGICAL_CHANNEL_COUNT],
    TlConfigJournalDiagnostics *diagnostics);
#endif
TlConfigJournalStatus tl_config_journal_load_model(TlConfigJournal *journal,
                                                    TlChannelModel *model,
                                                    TlConfigJournalDiagnostics *diagnostics);
bool tl_config_journal_validate_configuration(
    const TlChannelConfiguration configuration[TL_LOGICAL_CHANNEL_COUNT]);
uint32_t tl_config_journal_crc32(const uint8_t *data, size_t length);

#endif
