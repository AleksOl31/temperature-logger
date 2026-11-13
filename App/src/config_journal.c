#include "config_journal.h"

#include <limits.h>
#include <string.h>

#if TL_ENABLE_FLASH_DIAGNOSTICS
static uint32_t timing_now(const TlConfigJournal *journal) {
    return journal->timing_now_us == NULL ? 0U : journal->timing_now_us(journal->timing_context);
}

static void timing_reset(TlConfigJournal *journal) {
    if (journal->timing != NULL) memset(journal->timing, 0, sizeof(*journal->timing));
}

static void timing_add(uint32_t *destination, uint32_t start, uint32_t end) {
    *destination += end - start; /* TIM2-compatible unsigned wrap arithmetic. */
}

static bool timed_program(TlConfigJournal *journal, uint8_t sector, uint32_t offset,
                          const uint8_t *source, size_t length) {
    uint32_t start = timing_now(journal);
    bool ok = journal->flash.program(journal->flash.context, sector, offset, source, length);
    if (journal->timing != NULL) timing_add(&journal->timing->program_cfg_us, start, timing_now(journal));
    return ok;
}

static bool timed_verify_read(TlConfigJournal *journal, uint8_t sector, uint32_t offset,
                              uint8_t *destination, size_t length) {
    uint32_t start = timing_now(journal);
    bool ok = journal->flash.read(journal->flash.context, sector, offset, destination, length);
    if (journal->timing != NULL) timing_add(&journal->timing->verify_cfg_us, start, timing_now(journal));
    return ok;
}
#else
#define timed_program(journal, sector, offset, source, length) \
    ((journal)->flash.program((journal)->flash.context, (sector), (offset), (source), (length)))
#define timed_verify_read(journal, sector, offset, destination, length) \
    ((journal)->flash.read((journal)->flash.context, (sector), (offset), (destination), (length)))
#endif

enum {
    TL_CONFIG_MAGIC = 0x31474643U, /* CFG1 */
    TL_CONFIG_COMMIT = 0x54494D43U, /* CMIT */
    TL_CONFIG_HEADER_SIZE = 16U,
    TL_CONFIG_ENTRY_SIZE = 25U,
    TL_CONFIG_PAYLOAD_SIZE = TL_LOGICAL_CHANNEL_COUNT * TL_CONFIG_ENTRY_SIZE,
    TL_CONFIG_CRC_OFFSET = 312U,
    TL_CONFIG_COMMIT_OFFSET = 316U
};

typedef struct {
    bool has_latest;
    bool ambiguous;
    TlChannelConfiguration latest[TL_LOGICAL_CHANNEL_COUNT];
    uint32_t generation;
    uint8_t sector;
    uint16_t next_slot[TL_CONFIG_JOURNAL_SECTOR_COUNT];
    uint16_t valid_records;
    uint16_t corrupt_records;
    uint16_t occupied_records;
} TlConfigJournalScan;

static uint16_t get_u16(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1] << 8U); }
static uint32_t get_u32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8U) | ((uint32_t)p[2] << 16U) | ((uint32_t)p[3] << 24U); }
static void put_u16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8U); }
static void put_u32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8U); p[2] = (uint8_t)(v >> 16U); p[3] = (uint8_t)(v >> 24U); }

uint32_t tl_config_journal_crc32(const uint8_t *data, size_t length) {
    uint32_t crc = UINT32_MAX;
    while (length-- != 0U) {
        crc ^= *data++;
        for (uint8_t bit = 0U; bit < 8U; ++bit) {
            crc = (crc >> 1U) ^ (0xEDB88320U & (uint32_t)-(int32_t)(crc & 1U));
        }
    }
    return crc ^ UINT32_MAX;
}

static bool erased(const uint8_t *p, size_t length) {
    while (length-- != 0U) if (*p++ != 0xFFU) return false;
    return true;
}

static bool configuration_equal(const TlChannelConfiguration *a,
                                const TlChannelConfiguration *b) {
    for (uint8_t i = 0U; i < TL_LOGICAL_CHANNEL_COUNT; ++i) {
        if (a[i].enabled != b[i].enabled || a[i].assigned != b[i].assigned ||
            strcmp((const char *)a[i].name, (const char *)b[i].name) != 0 ||
            memcmp(a[i].rom.bytes, b[i].rom.bytes, TL_DS18B20_ROM_SIZE) != 0) return false;
    }
    return true;
}

bool tl_config_journal_validate_configuration(const TlChannelConfiguration configuration[TL_LOGICAL_CHANNEL_COUNT]) {
    if (configuration == NULL) return false;
    for (uint8_t i = 0U; i < TL_LOGICAL_CHANNEL_COUNT; ++i) {
        const TlChannelConfiguration *channel = &configuration[i];
        bool terminated = false;
        for (uint8_t n = 0U; n <= TL_CHANNEL_NAME_MAX_BYTES; ++n)
            if (channel->name[n] == 0U) terminated = true;
        if (!terminated) return false;
        if (channel->enabled != false && channel->enabled != true) return false;
        if (channel->assigned != false && channel->assigned != true) return false;
        if (!channel->assigned) continue;
        if (!tl_ds18b20_rom_is_valid(&channel->rom)) return false;
        for (uint8_t j = 0U; j < i; ++j) {
            if (configuration[j].assigned &&
                memcmp(configuration[j].rom.bytes, channel->rom.bytes,
                       TL_DS18B20_ROM_SIZE) == 0) return false;
        }
    }
    return true;
}

static void encode(uint8_t record[TL_CONFIG_JOURNAL_RECORD_SIZE],
                   const TlChannelConfiguration configuration[TL_LOGICAL_CHANNEL_COUNT],
                   uint32_t generation) {
    memset(record, 0xFF, TL_CONFIG_JOURNAL_RECORD_SIZE);
    put_u32(&record[0], TL_CONFIG_MAGIC);
    put_u16(&record[4], TL_CONFIG_JOURNAL_FORMAT_VERSION);
    put_u16(&record[6], TL_CONFIG_JOURNAL_RECORD_SIZE);
    put_u32(&record[8], generation);
    put_u16(&record[12], TL_CONFIG_PAYLOAD_SIZE);
    record[14] = TL_LOGICAL_CHANNEL_COUNT;
    record[15] = 0U;
    for (uint8_t i = 0U; i < TL_LOGICAL_CHANNEL_COUNT; ++i) {
        uint8_t *entry = &record[TL_CONFIG_HEADER_SIZE + i * TL_CONFIG_ENTRY_SIZE];
        {
            uint8_t length = 0U;
            while (length < TL_CHANNEL_NAME_MAX_BYTES && configuration[i].name[length] != 0U) ++length;
            memset(entry, 0, TL_CHANNEL_NAME_MAX_BYTES + 1U);
            memcpy(entry, configuration[i].name, length);
            entry[length] = 0U;
        }
        entry[15] = configuration[i].enabled ? 1U : 0U;
        entry[16] = configuration[i].assigned ? 1U : 0U;
        memcpy(&entry[17], configuration[i].rom.bytes, TL_DS18B20_ROM_SIZE);
    }
    put_u32(&record[TL_CONFIG_CRC_OFFSET], tl_config_journal_crc32(record, TL_CONFIG_CRC_OFFSET));
    put_u32(&record[TL_CONFIG_COMMIT_OFFSET], TL_CONFIG_COMMIT);
}

static bool decode(const uint8_t record[TL_CONFIG_JOURNAL_RECORD_SIZE],
                   TlChannelConfiguration configuration[TL_LOGICAL_CHANNEL_COUNT], uint32_t *generation) {
    if (get_u32(&record[TL_CONFIG_COMMIT_OFFSET]) != TL_CONFIG_COMMIT ||
        get_u32(&record[0]) != TL_CONFIG_MAGIC ||
        get_u16(&record[4]) != TL_CONFIG_JOURNAL_FORMAT_VERSION ||
        get_u16(&record[6]) != TL_CONFIG_JOURNAL_RECORD_SIZE ||
        get_u16(&record[12]) != TL_CONFIG_PAYLOAD_SIZE || record[14] != TL_LOGICAL_CHANNEL_COUNT ||
        record[15] != 0U || get_u32(&record[TL_CONFIG_CRC_OFFSET]) !=
            tl_config_journal_crc32(record, TL_CONFIG_CRC_OFFSET)) return false;
    memset(configuration, 0, sizeof(TlChannelConfiguration) * TL_LOGICAL_CHANNEL_COUNT);
    for (uint8_t i = 0U; i < TL_LOGICAL_CHANNEL_COUNT; ++i) {
        const uint8_t *entry = &record[TL_CONFIG_HEADER_SIZE + i * TL_CONFIG_ENTRY_SIZE];
        memcpy(configuration[i].name, entry, TL_CHANNEL_NAME_MAX_BYTES + 1U);
        if (entry[15] > 1U || entry[16] > 1U) return false;
        configuration[i].enabled = entry[15] != 0U;
        configuration[i].assigned = entry[16] != 0U;
        memcpy(configuration[i].rom.bytes, &entry[17], TL_DS18B20_ROM_SIZE);
    }
    if (!tl_config_journal_validate_configuration(configuration)) return false;
    *generation = get_u32(&record[8]);
    return *generation != 0U;
}

static bool newer(uint32_t candidate, uint32_t current, bool *ambiguous) {
    uint32_t delta = candidate - current;
    if (delta == 0x80000000U) { *ambiguous = true; return false; }
    return delta != 0U && (int32_t)delta > 0;
}

static void diagnostics(const TlConfigJournal *journal, const TlConfigJournalScan *scan,
                        TlConfigJournalStatus status, TlConfigJournalDiagnostics *out) {
    if (out == NULL) return;
    memset(out, 0, sizeof(*out));
    out->status = status;
    out->generation = scan->generation;
    out->valid_records = scan->valid_records;
    out->corrupt_records = scan->corrupt_records;
    out->occupied_records = scan->occupied_records;
    out->active_sector = scan->sector;
    out->next_slot = scan->has_latest ? scan->next_slot[scan->sector] : 0U;
    out->maintenance_pending = scan->has_latest &&
        scan->next_slot[(uint8_t)(1U - scan->sector)] != 0U;
    out->flash_error = journal != NULL && journal->flash.last_error != NULL ?
        journal->flash.last_error(journal->flash.context) : 0U;
}

static TlConfigJournalStatus scan(TlConfigJournal *journal, TlConfigJournalScan *scan_result) {
    uint8_t record[TL_CONFIG_JOURNAL_RECORD_SIZE];
    memset(scan_result, 0, sizeof(*scan_result));
    for (uint8_t sector = 0U; sector < TL_CONFIG_JOURNAL_SECTOR_COUNT; ++sector) {
        uint16_t last_occupied = 0U;
        bool occupied = false;
        for (uint16_t slot = 0U; slot < TL_CONFIG_JOURNAL_RECORD_CAPACITY; ++slot) {
            TlChannelConfiguration decoded[TL_LOGICAL_CHANNEL_COUNT]; uint32_t generation;
            uint32_t offset = (uint32_t)slot * TL_CONFIG_JOURNAL_RECORD_SIZE;
            if (!journal->flash.read(journal->flash.context, sector, offset, record, sizeof(record)))
                return TL_CONFIG_JOURNAL_IO_ERROR;
            if (erased(record, sizeof(record))) continue;
            occupied = true; last_occupied = slot; ++scan_result->occupied_records;
            if (!decode(record, decoded, &generation)) { ++scan_result->corrupt_records; continue; }
            ++scan_result->valid_records;
            if (!scan_result->has_latest || newer(generation, scan_result->generation, &scan_result->ambiguous)) {
                scan_result->has_latest = true; scan_result->generation = generation; scan_result->sector = sector;
                memcpy(scan_result->latest, decoded, sizeof(decoded));
            } else if (generation == scan_result->generation &&
                       !configuration_equal(decoded, scan_result->latest)) scan_result->ambiguous = true;
        }
        scan_result->next_slot[sector] = occupied ? (uint16_t)(last_occupied + 1U) : 0U;
    }
    if (scan_result->ambiguous) return TL_CONFIG_JOURNAL_AMBIGUOUS;
    if (scan_result->has_latest) return TL_CONFIG_JOURNAL_OK;
    return scan_result->occupied_records == 0U ? TL_CONFIG_JOURNAL_EMPTY : TL_CONFIG_JOURNAL_CORRUPT;
}

bool tl_config_journal_init(TlConfigJournal *journal, const TlConfigFlash *flash) {
    if (journal == NULL || flash == NULL || flash->read == NULL || flash->program == NULL ||
        flash->erase_sector == NULL) return false;
    memset(journal, 0, sizeof(*journal)); journal->flash = *flash; journal->initialized = true; return true;
}

#if TL_ENABLE_FLASH_DIAGNOSTICS
void tl_config_journal_set_timing_source(TlConfigJournal *journal,
                                         uint32_t (*now_us)(void *context),
                                         void *context,
                                         TlConfigJournalTiming *timing) {
    if (journal == NULL) return;
    journal->timing_now_us = now_us;
    journal->timing_context = context;
    journal->timing = timing;
    timing_reset(journal);
}
#endif

TlConfigJournalStatus tl_config_journal_load(TlConfigJournal *journal,
    TlChannelConfiguration configuration[TL_LOGICAL_CHANNEL_COUNT], TlConfigJournalDiagnostics *out) {
    TlConfigJournalScan result; TlConfigJournalStatus status;
    if (journal == NULL || !journal->initialized || configuration == NULL) return TL_CONFIG_JOURNAL_INVALID_ARGUMENT;
    status = scan(journal, &result); diagnostics(journal, &result, status, out);
    if (status == TL_CONFIG_JOURNAL_OK) memcpy(configuration, result.latest, sizeof(result.latest));
    return status;
}

static bool program_record(TlConfigJournal *journal, uint8_t sector, uint16_t slot,
                           const TlChannelConfiguration configuration[TL_LOGICAL_CHANNEL_COUNT], uint32_t generation) {
    uint8_t record[TL_CONFIG_JOURNAL_RECORD_SIZE], verify[TL_CONFIG_JOURNAL_RECORD_SIZE];
    uint32_t offset = (uint32_t)slot * TL_CONFIG_JOURNAL_RECORD_SIZE;
    encode(record, configuration, generation);
    for (uint32_t i = 0U; i < TL_CONFIG_COMMIT_OFFSET; i += 4U)
        if (!timed_program(journal, sector, offset + i, &record[i], 4U)) return false;
    if (!timed_verify_read(journal, sector, offset, verify, TL_CONFIG_COMMIT_OFFSET) ||
        memcmp(record, verify, TL_CONFIG_COMMIT_OFFSET) != 0) return false;
    if (!timed_program(journal, sector, offset + TL_CONFIG_COMMIT_OFFSET,
                       &record[TL_CONFIG_COMMIT_OFFSET], 4U)) return false;
    if (!timed_verify_read(journal, sector, offset, verify, sizeof(verify))) return false;
    {
        TlChannelConfiguration decoded[TL_LOGICAL_CHANNEL_COUNT]; uint32_t verified_generation;
        return decode(verify, decoded, &verified_generation) && verified_generation == generation &&
               configuration_equal(decoded, configuration);
    }
}

TlConfigJournalStatus tl_config_journal_save(TlConfigJournal *journal,
    const TlChannelConfiguration configuration[TL_LOGICAL_CHANNEL_COUNT], TlConfigJournalDiagnostics *out) {
    TlConfigJournalScan result; TlConfigJournalStatus status; uint8_t target; uint16_t slot; uint32_t generation;
    if (journal == NULL || !journal->initialized || !tl_config_journal_validate_configuration(configuration)) {
        return TL_CONFIG_JOURNAL_INVALID_CONFIGURATION;
    }
#if TL_ENABLE_FLASH_DIAGNOSTICS
    timing_reset(journal);
#endif
    status = scan(journal, &result);
    if (status == TL_CONFIG_JOURNAL_AMBIGUOUS || status == TL_CONFIG_JOURNAL_CORRUPT || status == TL_CONFIG_JOURNAL_IO_ERROR) {
        diagnostics(journal, &result, status, out); return status;
    }
    if (status == TL_CONFIG_JOURNAL_OK && configuration_equal(result.latest, configuration)) {
        diagnostics(journal, &result, TL_CONFIG_JOURNAL_OK, out); return TL_CONFIG_JOURNAL_OK;
    }
    generation = result.has_latest ? result.generation + 1U : 1U;
    if (generation == 0U) generation = 1U;
    target = result.has_latest ? result.sector : 0U;
    slot = result.next_slot[target];
    if (slot >= TL_CONFIG_JOURNAL_RECORD_CAPACITY) {
        uint8_t old = target; target = (uint8_t)(1U - target); slot = 0U;
        /* The old sector holds the latest verified record until new one commits. */
#if TL_ENABLE_FLASH_DIAGNOSTICS
        uint32_t erase_started_us = timing_now(journal);
        if (journal->timing != NULL) journal->timing->rollover = true;
#endif
        if (!journal->flash.erase_sector(journal->flash.context, target)) {
#if TL_ENABLE_FLASH_DIAGNOSTICS
            if (journal->timing != NULL)
                timing_add(&journal->timing->erase_spare_us, erase_started_us, timing_now(journal));
#endif
            diagnostics(journal, &result, TL_CONFIG_JOURNAL_IO_ERROR, out); return TL_CONFIG_JOURNAL_IO_ERROR;
        }
#if TL_ENABLE_FLASH_DIAGNOSTICS
        if (journal->timing != NULL)
            timing_add(&journal->timing->erase_spare_us, erase_started_us, timing_now(journal));
#endif
        if (!program_record(journal, target, slot, configuration, generation)) {
            diagnostics(journal, &result, TL_CONFIG_JOURNAL_VERIFY_ERROR, out); return TL_CONFIG_JOURNAL_VERIFY_ERROR;
        }
        /* Failure or power loss here is safe: target already contains the latest record. */
#if TL_ENABLE_FLASH_DIAGNOSTICS
        erase_started_us = timing_now(journal);
#endif
        (void)journal->flash.erase_sector(journal->flash.context, old);
#if TL_ENABLE_FLASH_DIAGNOSTICS
        if (journal->timing != NULL)
            timing_add(&journal->timing->erase_old_us, erase_started_us, timing_now(journal));
#endif
    } else if (!program_record(journal, target, slot, configuration, generation)) {
        diagnostics(journal, &result, TL_CONFIG_JOURNAL_VERIFY_ERROR, out); return TL_CONFIG_JOURNAL_VERIFY_ERROR;
    }
    status = scan(journal, &result); diagnostics(journal, &result, status, out); return status;
}

#if TL_ENABLE_FLASH_DIAGNOSTICS
TlConfigJournalStatus tl_config_journal_diagnostic_append_sector6(
    TlConfigJournal *journal,
    const TlChannelConfiguration configuration[TL_LOGICAL_CHANNEL_COUNT],
    TlConfigJournalDiagnostics *out) {
    TlConfigJournalScan result;
    TlConfigJournalStatus status;
    uint16_t slot;
    uint32_t generation;

    if (journal == NULL || !journal->initialized ||
        !tl_config_journal_validate_configuration(configuration)) {
        return TL_CONFIG_JOURNAL_INVALID_CONFIGURATION;
    }
    timing_reset(journal);
    status = scan(journal, &result);
    if (status != TL_CONFIG_JOURNAL_OK) {
        diagnostics(journal, &result, status, out);
        return status;
    }
    /* This is deliberately stricter than tl_config_journal_save(): the
       hardware diagnostic starts from sector 6 and is forbidden to cross to
       sector 7 or to erase either sector. */
    if (result.sector != 0U || !configuration_equal(result.latest, configuration) ||
        result.next_slot[0] >= TL_CONFIG_JOURNAL_RECORD_CAPACITY) {
        diagnostics(journal, &result, TL_CONFIG_JOURNAL_DIAGNOSTIC_LIMIT, out);
        return TL_CONFIG_JOURNAL_DIAGNOSTIC_LIMIT;
    }
    slot = result.next_slot[0];
    generation = result.generation + 1U;
    if (generation == 0U) generation = 1U;
    if (!program_record(journal, 0U, slot, configuration, generation)) {
        diagnostics(journal, &result, TL_CONFIG_JOURNAL_VERIFY_ERROR, out);
        return TL_CONFIG_JOURNAL_VERIFY_ERROR;
    }
    status = scan(journal, &result);
    diagnostics(journal, &result, status, out);
    if (status != TL_CONFIG_JOURNAL_OK || result.sector != 0U ||
        result.generation != generation || result.next_slot[0] != (uint16_t)(slot + 1U) ||
        !configuration_equal(result.latest, configuration)) {
        return TL_CONFIG_JOURNAL_VERIFY_ERROR;
    }
    return TL_CONFIG_JOURNAL_OK;
}
#endif

TlConfigJournalStatus tl_config_journal_load_model(TlConfigJournal *journal, TlChannelModel *model,
                                                    TlConfigJournalDiagnostics *out) {
    TlChannelConfiguration configuration[TL_LOGICAL_CHANNEL_COUNT];
    TlConfigJournalStatus status;
    if (model == NULL) return TL_CONFIG_JOURNAL_INVALID_ARGUMENT;
    status = tl_config_journal_load(journal, configuration, out);
    if (status == TL_CONFIG_JOURNAL_OK) {
        memcpy(model->committed, configuration, sizeof(configuration));
        memcpy(model->draft, configuration, sizeof(configuration));
        model->draft_active = false;
    }
    return status;
}
