#include "channel_model.h"
#include "channel_service.h"
#include <assert.h>
#include <string.h>

static TlDs18b20Rom make_rom(uint8_t serial) {
    TlDs18b20Rom rom = {{0}}; rom.bytes[0] = 0x28U;
    for (uint8_t i = 1U; i < 7U; ++i) rom.bytes[i] = (uint8_t)(serial + i);
    rom.bytes[7] = tl_ds18b20_crc8(rom.bytes, 7U); return rom;
}
typedef struct { bool allow, pending; uint32_t calls; } PersistenceFake;
static TlChannelPersistStatus persist_fake(void *context, const TlChannelConfiguration configuration[TL_LOGICAL_CHANNEL_COUNT]) {
    PersistenceFake *fake = context; ++fake->calls;
    if (fake->pending) return TL_CHANNEL_PERSIST_PENDING;
    return fake->allow && tl_channel_validate_configuration(configuration) == TL_CHANNEL_RESULT_OK ?
        TL_CHANNEL_PERSIST_SAVED : TL_CHANNEL_PERSIST_FAILED;
}
int main(void) {
    TlChannelModel model, service_model; TlDs18b20Service service = {0}; TlDs18b20Rom one = make_rom(1U), two = make_rom(2U), three = make_rom(3U); const uint8_t name[] = {0xD2U,0xC5U,0xD1U,0xD2U};
    TlChannelService binding; PersistenceFake persistence_fake = { false, false, 0U }; TlNextionEvent event = { .kind = TL_NEXTION_EVENT_BINDING, .request_id = 99U, .binding_action = 0U };
    tl_channel_model_init(&model);
    for (size_t i = 0U; i < TL_LOGICAL_CHANNEL_COUNT; ++i) { assert(tl_channel_committed(&model,(uint8_t)i)->enabled); assert(!tl_channel_committed(&model,(uint8_t)i)->assigned); }
    assert(!tl_channel_index_is_valid(10U));
    tl_channel_model_init(&service_model); tl_channel_service_init(&binding, &service_model); assert(tl_channel_service_handle(&binding, &event).code == TL_BIND_REPLY_OK);
    event.binding_action = 3U; event.channel = 1U; event.rom = one; event.request_id = 100U;
    assert(tl_channel_service_handle(&binding, &event).code == TL_BIND_REPLY_DRAFT);
    assert(tl_channel_service_handle(&binding, &event).code == TL_BIND_REPLY_DRAFT);
    { TlChannelPersistence persistence = { &persistence_fake, persist_fake }; tl_channel_service_set_persistence(&binding, &persistence); }
    event.binding_action = 1U; event.request_id = 101U;
    assert(tl_channel_service_handle(&binding, &event).code == TL_BIND_REPLY_STORAGE);
    assert(!service_model.committed[0].assigned && persistence_fake.calls == 1U);
    persistence_fake.allow = true;
    assert(tl_channel_service_handle(&binding, &event).code == TL_BIND_REPLY_STORAGE);
    event.request_id = 102U;
    assert(tl_channel_service_handle(&binding, &event).code == TL_BIND_REPLY_COMMITTED);
    tl_channel_begin_draft(&service_model);
    event.binding_action = TL_NEXTION_BIND_REMOVE; event.channel = 1U; event.request_id = 103U;
    assert(tl_channel_service_handle(&binding, &event).code == TL_BIND_REPLY_DRAFT);
    event.binding_action = TL_NEXTION_BIND_COMMIT; event.channel = 0U; event.request_id = 104U;
    persistence_fake.pending = true;
    assert(tl_channel_service_handle(&binding, &event).code == TL_BIND_REPLY_PENDING);
    assert(tl_channel_service_commit_pending(&binding));
    assert(tl_channel_service_handle(&binding, &event).code == TL_BIND_REPLY_PENDING);
    event.binding_action = TL_NEXTION_BIND_CANCEL;
    assert(tl_channel_service_handle(&binding, &event).code == TL_BIND_REPLY_CONFLICT);
    event.binding_action = TL_NEXTION_BIND_COMMIT;
    event.request_id = 105U;
    assert(tl_channel_service_handle(&binding, &event).code == TL_BIND_REPLY_CONFLICT);
    event.request_id = 104U;
    persistence_fake.pending = false;
    persistence_fake.allow = true;
    assert(tl_channel_service_finish_commit(&binding).code == TL_BIND_REPLY_COMMITTED);
    assert(!tl_channel_service_commit_pending(&binding));
    assert(!service_model.committed[0].assigned);
    { uint32_t calls_after_success = persistence_fake.calls;
      assert(tl_channel_service_handle(&binding, &event).code == TL_BIND_REPLY_COMMITTED);
      assert(persistence_fake.calls == calls_after_success); }
    tl_channel_begin_draft(&service_model);
    event.binding_action = TL_NEXTION_BIND_ENABLE; event.channel = 1U; event.value = 0U;
    event.request_id = 106U;
    assert(tl_channel_service_handle(&binding, &event).code == TL_BIND_REPLY_DRAFT);
    event.binding_action = TL_NEXTION_BIND_COMMIT; event.channel = 0U; event.request_id = 107U;
    persistence_fake.pending = true;
    assert(tl_channel_service_handle(&binding, &event).code == TL_BIND_REPLY_PENDING);
    assert(tl_channel_service_fail_commit(&binding).code == TL_BIND_REPLY_STORAGE);
    assert(!tl_channel_service_commit_pending(&binding));
    assert(service_model.committed[0].enabled);
    assert(service_model.draft_active);
    { uint32_t calls_after_failure = persistence_fake.calls;
      assert(tl_channel_service_handle(&binding, &event).code == TL_BIND_REPLY_STORAGE);
      assert(persistence_fake.calls == calls_after_failure); }
    tl_channel_begin_draft(&model); assert(tl_channel_draft_set_name(&model,0U,name,sizeof(name)) == TL_CHANNEL_RESULT_OK); assert(tl_channel_draft_assign(&model,0U,&one,false) == TL_CHANNEL_RESULT_OK); assert(tl_channel_draft_assign(&model,1U,&one,false) == TL_CHANNEL_RESULT_DUPLICATE_ROM); assert(tl_channel_draft_assign(&model,1U,&two,false) == TL_CHANNEL_RESULT_OK); assert(tl_channel_apply_draft(&model) == TL_CHANNEL_RESULT_OK); assert(memcmp(tl_channel_committed(&model,0U)->name,name,sizeof(name)) == 0);
    tl_channel_begin_draft(&model); assert(tl_channel_draft_assign(&model,0U,&two,true) == TL_CHANNEL_RESULT_DUPLICATE_ROM); assert(tl_channel_draft_remove(&model,1U) == TL_CHANNEL_RESULT_OK); assert(tl_channel_draft_assign(&model,0U,&two,true) == TL_CHANNEL_RESULT_OK); tl_channel_cancel_draft(&model); assert(memcmp(&tl_channel_committed(&model,0U)->rom,&one,sizeof(one)) == 0);
    service.devices[4].registered=true; service.devices[4].present=true; service.devices[4].measurement_valid=true; service.devices[4].has_valid_measurement=true; service.devices[4].rom=one; service.devices[4].temperature_x100=2345; service.devices[4].measurement_timestamp_ms=1000U; service.devices[4].status=TL_DS18B20_STATUS_OK;
    tl_channel_refresh_measurements(&model,&service,2000U); assert(tl_channel_measurement(&model,0U)->status == TL_CHANNEL_OK);
    /* Re-discovery begins the next conversion with measurement_valid clear.
       The retained, fresh CRC-verified sample must still feed the logical
       channel instead of producing a transient ERR. */
    service.devices[4].measurement_valid=false;
    tl_channel_refresh_measurements(&model,&service,2100U); assert(tl_channel_measurement(&model,0U)->status == TL_CHANNEL_OK);
    service.devices[4].measurement_valid=true;
    service.devices[4].present=false; tl_channel_refresh_measurements(&model,&service,2100U); assert(tl_channel_measurement(&model,0U)->status == TL_CHANNEL_ABSENT);
    /* A committed replacement must invalidate the old value before the next
       DS18B20 refresh; otherwise a consumer could relabel it as the new ROM. */
    tl_channel_begin_draft(&model); assert(tl_channel_draft_assign(&model,0U,&three,true) == TL_CHANNEL_RESULT_OK); assert(tl_channel_apply_draft(&model) == TL_CHANNEL_RESULT_OK);
    assert(!tl_channel_measurement(&model,0U)->has_valid_measurement);
    assert(tl_channel_measurement(&model,0U)->status == TL_CHANNEL_INVALID);
    tl_channel_begin_draft(&model); assert(tl_channel_draft_set_enabled(&model,0U,false) == TL_CHANNEL_RESULT_OK); assert(tl_channel_apply_draft(&model) == TL_CHANNEL_RESULT_OK); tl_channel_refresh_measurements(&model,&service,2200U); assert(tl_channel_measurement(&model,0U)->status == TL_CHANNEL_DISABLED);
    return 0;
}
