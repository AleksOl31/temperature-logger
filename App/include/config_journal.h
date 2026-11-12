#ifndef TL_CONFIG_JOURNAL_H
#define TL_CONFIG_JOURNAL_H

#include "channel_model.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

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
    TL_CONFIG_JOURNAL_INVALID_CONFIGURATION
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
} TlConfigJournal;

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
TlConfigJournalStatus tl_config_journal_load_model(TlConfigJournal *journal,
                                                    TlChannelModel *model,
                                                    TlConfigJournalDiagnostics *diagnostics);
bool tl_config_journal_validate_configuration(
    const TlChannelConfiguration configuration[TL_LOGICAL_CHANNEL_COUNT]);
uint32_t tl_config_journal_crc32(const uint8_t *data, size_t length);

#endif
