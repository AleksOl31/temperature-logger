#include "config_journal.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint8_t bytes[TL_CONFIG_JOURNAL_SECTOR_COUNT][TL_CONFIG_JOURNAL_SECTOR_SIZE];
    uint32_t error, program_calls, erase_calls, read_calls, now_us;
    uint32_t fail_program_at, fail_erase_at, fail_read_at;
    bool partial_erase;
} FakeFlash;

static void fake_init(FakeFlash *flash) {
    memset(flash, 0, sizeof(*flash));
    memset(flash->bytes, 0xFF, sizeof(flash->bytes));
}
static bool fake_read(void *context, uint8_t sector, uint32_t offset, uint8_t *out, size_t length) {
    FakeFlash *f = context; ++f->read_calls; f->now_us += 3U;
    if (sector >= 2U || offset > TL_CONFIG_JOURNAL_SECTOR_SIZE || length > TL_CONFIG_JOURNAL_SECTOR_SIZE - offset ||
        (f->fail_read_at != 0U && f->read_calls == f->fail_read_at)) { f->error = 1U; return false; }
    memcpy(out, &f->bytes[sector][offset], length); return true;
}
static bool fake_program(void *context, uint8_t sector, uint32_t offset, const uint8_t *in, size_t length) {
    FakeFlash *f = context; ++f->program_calls; f->now_us += 7U;
    if (sector >= 2U || (offset & 3U) != 0U || (length & 3U) != 0U || length == 0U ||
        offset > TL_CONFIG_JOURNAL_SECTOR_SIZE || length > TL_CONFIG_JOURNAL_SECTOR_SIZE - offset ||
        (f->fail_program_at != 0U && f->program_calls == f->fail_program_at)) { f->error = 2U; return false; }
    for (size_t i = 0U; i < length; ++i) if ((uint8_t)(~f->bytes[sector][offset + i]) & in[i]) { f->error = 3U; return false; }
    for (size_t i = 0U; i < length; ++i) f->bytes[sector][offset + i] &= in[i];
    return true;
}
static bool fake_erase(void *context, uint8_t sector) {
    FakeFlash *f = context; ++f->erase_calls; f->now_us += 200000U;
    if (sector >= 2U || (f->fail_erase_at != 0U && f->erase_calls == f->fail_erase_at)) {
        if (sector < 2U && f->partial_erase) memset(f->bytes[sector], 0xFF, TL_CONFIG_JOURNAL_SECTOR_SIZE / 2U);
        f->error = 4U; return false;
    }
    memset(f->bytes[sector], 0xFF, TL_CONFIG_JOURNAL_SECTOR_SIZE); return true;
}
static uint32_t fake_error(void *context) { return ((FakeFlash *)context)->error; }
#if TL_ENABLE_FLASH_DIAGNOSTICS
static uint32_t fake_now_us(void *context) { return ((FakeFlash *)context)->now_us; }
#endif
static void put_u32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8U); p[2] = (uint8_t)(v >> 16U); p[3] = (uint8_t)(v >> 24U); }
static TlConfigFlash backend(FakeFlash *f) {
    TlConfigFlash result = { f, fake_read, fake_program, fake_erase, fake_error }; return result;
}
static void config(TlChannelConfiguration out[TL_LOGICAL_CHANNEL_COUNT], uint8_t seed) {
    memset(out, 0, sizeof(TlChannelConfiguration) * TL_LOGICAL_CHANNEL_COUNT);
    for (uint8_t i = 0U; i < TL_LOGICAL_CHANNEL_COUNT; ++i) {
        out[i].enabled = (i & 1U) == 0U;
        out[i].assigned = true;
        out[i].name[0] = (uint8_t)(0xB0U + (i % 32U)); /* ISO-8859-5 byte */
        out[i].name[1] = (uint8_t)('0' + i); out[i].name[2] = 0U;
        out[i].rom.bytes[0] = 0x28U;
        for (uint8_t b = 1U; b < 7U; ++b) out[i].rom.bytes[b] = (uint8_t)(seed + i * 7U + b);
        out[i].rom.bytes[7] = tl_ds18b20_crc8(out[i].rom.bytes, 7U);
    }
}
static void expect_load(TlConfigJournal *journal, const TlChannelConfiguration expected[TL_LOGICAL_CHANNEL_COUNT]) {
    TlChannelConfiguration actual[TL_LOGICAL_CHANNEL_COUNT]; TlConfigJournalDiagnostics d;
    assert(tl_config_journal_load(journal, actual, &d) == TL_CONFIG_JOURNAL_OK);
    for (uint8_t i = 0U; i < TL_LOGICAL_CHANNEL_COUNT; ++i) {
        assert(strcmp((const char *)actual[i].name, (const char *)expected[i].name) == 0);
        assert(actual[i].enabled == expected[i].enabled);
        assert(actual[i].assigned == expected[i].assigned);
        assert(memcmp(actual[i].rom.bytes, expected[i].rom.bytes, TL_DS18B20_ROM_SIZE) == 0);
    }
}
static void test_empty_and_first_save(void) {
    FakeFlash f; TlConfigJournal j; TlChannelConfiguration c[10], loaded[10]; TlConfigJournalDiagnostics d;
    fake_init(&f);
    { TlConfigFlash b = backend(&f); assert(tl_config_journal_init(&j, &b)); }
    assert(tl_config_journal_load(&j, loaded, &d) == TL_CONFIG_JOURNAL_EMPTY);
    config(c, 1U); assert(tl_config_journal_save(&j, c, &d) == TL_CONFIG_JOURNAL_OK);
    assert(d.generation == 1U);
    expect_load(&j, c);
}
static void test_crc_partial_and_previous(void) {
    FakeFlash f; TlConfigJournal j; TlConfigFlash b; TlChannelConfiguration a[10], newer[10];
    fake_init(&f); b = backend(&f); assert(tl_config_journal_init(&j, &b)); config(a, 1U); config(newer, 2U);
    assert(tl_config_journal_save(&j, a, NULL) == TL_CONFIG_JOURNAL_OK);
    f.fail_program_at = f.program_calls + 2U;
    assert(tl_config_journal_save(&j, newer, NULL) == TL_CONFIG_JOURNAL_VERIFY_ERROR);
    expect_load(&j, a); /* power loss before commit marker leaves previous valid */
    f.fail_program_at = 0U;
    assert(tl_config_journal_save(&j, newer, NULL) == TL_CONFIG_JOURNAL_OK);
    f.bytes[0][2U * TL_CONFIG_JOURNAL_RECORD_SIZE + 20U] ^= 1U; /* corrupt latest CRC */
    expect_load(&j, a);
}
static void test_rollover_and_erase_interruption(void) {
    FakeFlash f; TlConfigJournal j; TlConfigFlash b; TlChannelConfiguration c[10], before[10], after[10];
    fake_init(&f); b = backend(&f); assert(tl_config_journal_init(&j, &b)); config(c, 3U);
#if TL_ENABLE_FLASH_DIAGNOSTICS
    {
        TlConfigJournalTiming timing;
        tl_config_journal_set_timing_source(&j, fake_now_us, &f, &timing);
        for (uint16_t i = 0U; i < TL_CONFIG_JOURNAL_RECORD_CAPACITY; ++i) {
            c[0].name[1] = (uint8_t)(i & 0x7FU); c[0].name[2] = 0U;
            assert(tl_config_journal_save(&j, c, NULL) == TL_CONFIG_JOURNAL_OK);
        }
        memcpy(before, c, sizeof(before)); config(after, 8U);
        f.fail_erase_at = f.erase_calls + 2U; f.partial_erase = true;
        assert(tl_config_journal_save(&j, after, NULL) == TL_CONFIG_JOURNAL_OK);
        assert(timing.rollover && timing.erase_spare_us == 200000U &&
               timing.erase_old_us == 200000U && timing.program_cfg_us != 0U &&
               timing.verify_cfg_us != 0U);
    }
#else
    for (uint16_t i = 0U; i < TL_CONFIG_JOURNAL_RECORD_CAPACITY; ++i) {
        c[0].name[1] = (uint8_t)(i & 0x7FU); c[0].name[2] = 0U;
        assert(tl_config_journal_save(&j, c, NULL) == TL_CONFIG_JOURNAL_OK);
    }
    memcpy(before, c, sizeof(before)); config(after, 8U);
    f.fail_erase_at = f.erase_calls + 2U; f.partial_erase = true;
    assert(tl_config_journal_save(&j, after, NULL) == TL_CONFIG_JOURNAL_OK);
#endif
    expect_load(&j, after); /* target committed before stale source erase */
    (void)before;
}
static void test_read_program_erase_errors_and_idempotence(void) {
    FakeFlash f; TlConfigJournal j; TlConfigFlash b; TlChannelConfiguration c[10]; TlConfigJournalDiagnostics d;
    fake_init(&f); b = backend(&f); assert(tl_config_journal_init(&j, &b)); config(c, 9U);
    f.fail_read_at = 1U; assert(tl_config_journal_save(&j, c, &d) == TL_CONFIG_JOURNAL_IO_ERROR);
    f.fail_read_at = 0U; assert(tl_config_journal_save(&j, c, &d) == TL_CONFIG_JOURNAL_OK);
    uint32_t generation = d.generation;
    assert(tl_config_journal_save(&j, c, &d) == TL_CONFIG_JOURNAL_OK && d.generation == generation);
    /* Exercise erase failure on rollover; old sector remains authoritative. */
    for (uint16_t i = 1U; i < TL_CONFIG_JOURNAL_RECORD_CAPACITY; ++i) {
        c[0].name[1] = (uint8_t)(i & 0x7FU); assert(tl_config_journal_save(&j, c, NULL) == TL_CONFIG_JOURNAL_OK);
    }
    config(c, 10U); f.fail_erase_at = f.erase_calls + 1U;
    assert(tl_config_journal_save(&j, c, NULL) == TL_CONFIG_JOURNAL_IO_ERROR);
}
static void test_generation_wrap_and_model_restore(void) {
    FakeFlash f; TlConfigJournal j; TlConfigFlash b; TlChannelConfiguration a[10], newer[10];
    TlChannelModel model; TlConfigJournalDiagnostics d;
    fake_init(&f); b = backend(&f); assert(tl_config_journal_init(&j, &b)); config(a, 12U); config(newer, 13U);
    assert(tl_config_journal_save(&j, a, NULL) == TL_CONFIG_JOURNAL_OK);
    /* Model an already-programmed predecessor at UINT32_MAX; its CRC remains valid. */
    put_u32(&f.bytes[0][8], UINT32_MAX);
    put_u32(&f.bytes[0][312], tl_config_journal_crc32(f.bytes[0], 312U));
    assert(tl_config_journal_save(&j, newer, &d) == TL_CONFIG_JOURNAL_OK);
    assert(d.generation == 1U); expect_load(&j, newer);
    tl_channel_model_init(&model);
    assert(tl_config_journal_load_model(&j, &model, &d) == TL_CONFIG_JOURNAL_OK);
    assert(strcmp((const char *)model.committed[0].name, (const char *)newer[0].name) == 0);
    assert(!model.draft_active);
}
#if TL_ENABLE_FLASH_DIAGNOSTICS
static void test_diagnostic_fill_sector6_without_rollover(void) {
    FakeFlash f; TlConfigFlash b; TlConfigJournal j, after_reset;
    TlChannelConfiguration first[10], flash2[10], loaded[10];
    TlConfigJournalDiagnostics d;
    uint8_t sector7_before[TL_CONFIG_JOURNAL_SECTOR_SIZE];
    uint32_t erase_before, program_before;
    TlConfigJournal *active = &j;

    fake_init(&f); b = backend(&f); assert(tl_config_journal_init(&j, &b));
    config(first, 40U); config(flash2, 41U);
    memcpy(flash2[0].name, "FLASH2", 7U);
    assert(tl_config_journal_save(&j, first, &d) == TL_CONFIG_JOURNAL_OK);
    assert(tl_config_journal_save(&j, flash2, &d) == TL_CONFIG_JOURNAL_OK);
    assert(d.active_sector == 0U && d.next_slot == 2U && d.generation == 2U);
    memcpy(sector7_before, f.bytes[1], sizeof(sector7_before));
    erase_before = f.erase_calls; program_before = f.program_calls;

    /* An interrupted run is recoverable: a new journal object sees the
       latest completed append, but does not perform another one itself. */
    for (uint16_t slot = 2U; slot < 19U; ++slot) {
        assert(tl_config_journal_diagnostic_append_sector6(active, flash2, &d) ==
               TL_CONFIG_JOURNAL_OK);
    }
    assert(d.next_slot == 19U && d.generation == 19U);
    assert(tl_config_journal_init(&after_reset, &b));
    assert(tl_config_journal_load(&after_reset, loaded, &d) == TL_CONFIG_JOURNAL_OK);
    assert(d.next_slot == 19U && d.generation == 19U);
    for (uint8_t i = 0U; i < TL_LOGICAL_CHANNEL_COUNT; ++i) {
        assert(strcmp((const char *)loaded[i].name, (const char *)flash2[i].name) == 0);
        assert(loaded[i].enabled == flash2[i].enabled && loaded[i].assigned == flash2[i].assigned);
        assert(memcmp(loaded[i].rom.bytes, flash2[i].rom.bytes, TL_DS18B20_ROM_SIZE) == 0);
    }
    active = &after_reset;

    /* 407 append operations populate slots 2..408.  The payload does not
       change: only the normal CFG1 generation advances. */
    for (uint16_t slot = 19U; slot < TL_CONFIG_JOURNAL_RECORD_CAPACITY; ++slot) {
        assert(tl_config_journal_diagnostic_append_sector6(active, flash2, &d) ==
               TL_CONFIG_JOURNAL_OK);
        assert(d.active_sector == 0U && d.next_slot == (uint16_t)(slot + 1U));
        assert(d.generation == (uint32_t)slot + 1U);
    }
    assert(d.next_slot == TL_CONFIG_JOURNAL_RECORD_CAPACITY && d.generation == 409U);
    assert(f.erase_calls == erase_before);
    assert(memcmp(f.bytes[1], sector7_before, sizeof(sector7_before)) == 0);
    assert(f.program_calls > program_before);
    expect_load(active, flash2);

    /* The next diagnostic call is rejected before the production rollover
       branch, with both sectors unchanged. */
    assert(tl_config_journal_diagnostic_append_sector6(active, flash2, &d) ==
           TL_CONFIG_JOURNAL_DIAGNOSTIC_LIMIT);
    assert(f.erase_calls == erase_before);
    assert(memcmp(f.bytes[1], sector7_before, sizeof(sector7_before)) == 0);

    /* A new journal object models Reset: it loads the last valid CFG1 and
       does not restart the diagnostic fill automatically. */
    assert(tl_config_journal_init(&after_reset, &b));
    assert(tl_config_journal_load(&after_reset, loaded, &d) == TL_CONFIG_JOURNAL_OK);
    assert(d.next_slot == TL_CONFIG_JOURNAL_RECORD_CAPACITY && d.generation == 409U);
    for (uint8_t i = 0U; i < TL_LOGICAL_CHANNEL_COUNT; ++i) {
        assert(strcmp((const char *)loaded[i].name, (const char *)flash2[i].name) == 0);
        assert(loaded[i].enabled == flash2[i].enabled && loaded[i].assigned == flash2[i].assigned);
        assert(memcmp(loaded[i].rom.bytes, flash2[i].rom.bytes, TL_DS18B20_ROM_SIZE) == 0);
    }

    /* A failed append never erases sector 7 and the previous valid CFG1
       remains recoverable after reinitialisation. */
    fake_init(&f); b = backend(&f); assert(tl_config_journal_init(&j, &b));
    assert(tl_config_journal_save(&j, first, NULL) == TL_CONFIG_JOURNAL_OK);
    assert(tl_config_journal_save(&j, flash2, NULL) == TL_CONFIG_JOURNAL_OK);
    f.fail_program_at = f.program_calls + 2U;
    assert(tl_config_journal_diagnostic_append_sector6(&j, flash2, &d) ==
           TL_CONFIG_JOURNAL_VERIFY_ERROR);
    assert(f.erase_calls == 0U);
    assert(tl_config_journal_init(&after_reset, &b));
    expect_load(&after_reset, flash2);
}
#endif
int main(void) {
    test_empty_and_first_save(); test_crc_partial_and_previous();
    test_rollover_and_erase_interruption(); test_read_program_erase_errors_and_idempotence();
    test_generation_wrap_and_model_restore();
#if TL_ENABLE_FLASH_DIAGNOSTICS
    test_diagnostic_fill_sector6_without_rollover();
#endif
    puts("PASS config journal"); return 0;
}
