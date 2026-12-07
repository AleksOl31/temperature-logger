#include "app.h"
#include "onewire_fake.h"

#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #x); return false; } } while (0)

static uint32_t now_ms;
static TlDs18b20Service service;
static struct {
    uint32_t ready_ms;
    uint8_t conversion_complete_count;
    uint8_t read_count;
    uint8_t successful_reads;
    uint8_t finished_count;
    bool finished_conversion;
} cycle_trace;

static TlDs18b20Rom make_rom(uint32_t serial) {
    TlDs18b20Rom rom = {{0}};
    rom.bytes[0] = 0x28U;
    rom.bytes[1] = (uint8_t)serial;
    rom.bytes[2] = (uint8_t)(serial >> 8U);
    rom.bytes[3] = (uint8_t)(serial >> 16U);
    rom.bytes[4] = (uint8_t)(serial >> 24U);
    rom.bytes[5] = (uint8_t)(serial ^ 0x5AU);
    rom.bytes[6] = (uint8_t)((serial >> 8U) ^ 0xA5U);
    rom.bytes[7] = tl_ds18b20_crc8(rom.bytes, 7U);
    return rom;
}

static bool begin(void) {
    TlOneWireBus bus;
    now_ms = 0U;
    tl_onewire_fake_reset();
    bus = tl_onewire_fake_bus();
    CHECK(tl_ds18b20_init(&service, &bus, NULL, now_ms));
    return true;
}

static bool poll_once(void) { tl_ds18b20_poll(&service, now_ms); now_ms += 10U; return true; }
static bool until_discovery(uint32_t cycles) {
    for (uint32_t n = 0U; n < 4000U; ++n) { TlDs18b20Diagnostics d; tl_ds18b20_get_diagnostics(&service, &d); if (d.completed_discovery_cycles >= cycles) return true; poll_once(); } return false;
}
static bool until_valid(const TlDs18b20Rom *rom, int16_t value) {
    for (uint32_t n = 0U; n < 4000U; ++n) { TlDs18b20Device d; if (tl_ds18b20_find_device(&service, rom, &d) && d.measurement_valid) return d.temperature_x100 == value; poll_once(); } return false;
}
static bool until_updated(const TlDs18b20Rom *rom, int16_t value, uint32_t previous_timestamp) {
    for (uint32_t n = 0U; n < 4000U; ++n) { TlDs18b20Device d; if (tl_ds18b20_find_device(&service, rom, &d) && d.measurement_valid && d.measurement_timestamp_ms != previous_timestamp) return d.temperature_x100 == value; poll_once(); } return false;
}

static bool test_crc(void) { TlDs18b20Rom rom = make_rom(1U); CHECK(tl_ds18b20_crc8(rom.bytes, 8U) == 0U); CHECK(tl_ds18b20_rom_is_valid(&rom)); return true; }
static bool test_bad_rom_crc(void) { TlDs18b20Rom rom = make_rom(2U); rom.bytes[7] ^= 1U; CHECK(!tl_ds18b20_rom_is_valid(&rom)); return true; }
static bool test_one(void) { TlDs18b20Rom rom = make_rom(3U); CHECK(begin()); CHECK(tl_onewire_fake_add(&rom, 400)); CHECK(until_discovery(1)); CHECK(tl_ds18b20_present_count(&service) == 1U); return true; }
static bool test_many(void) { CHECK(begin()); for (uint8_t n = 0; n < 4; ++n) { TlDs18b20Rom r = make_rom(n); CHECK(tl_onewire_fake_add(&r, 400)); } CHECK(until_discovery(1)); CHECK(tl_ds18b20_present_count(&service) == 4U); return true; }
static bool test_ten(void) { CHECK(begin()); for (uint8_t n = 0; n < 10; ++n) { TlDs18b20Rom r = make_rom(n); CHECK(tl_onewire_fake_add(&r, 400)); } CHECK(until_discovery(1)); CHECK(tl_ds18b20_present_count(&service) == 10U); return true; }
static bool test_eleven(void) { TlDs18b20Diagnostics d; CHECK(begin()); for (uint8_t n = 0; n < 11; ++n) { TlDs18b20Rom r = make_rom(n); CHECK(tl_onewire_fake_add(&r, 400)); } CHECK(until_discovery(1)); tl_ds18b20_get_diagnostics(&service, &d); CHECK(tl_ds18b20_present_count(&service) == 10U && d.device_limit_exceeded && d.overflow_events == 1U); return true; }
static bool test_none(void) { CHECK(begin()); CHECK(until_discovery(1)); CHECK(tl_ds18b20_present_count(&service) == 0U); return true; }
static bool test_presence_error(void) { TlDs18b20Diagnostics d; TlDs18b20Device device; TlDs18b20Rom r = make_rom(5); CHECK(begin()); CHECK(tl_onewire_fake_add(&r, 400)); CHECK(until_valid(&r,2500)); tl_onewire_fake_force_reset_failure(true); now_ms += 1200U; for (uint32_t n=0U;n<30U;++n) { poll_once(); if (tl_ds18b20_find_device(&service,&r,&device) && device.status==TL_DS18B20_STATUS_BUS_ERROR) break; } tl_ds18b20_get_diagnostics(&service,&d); CHECK(d.bus_errors > 0U && device.status == TL_DS18B20_STATUS_BUS_ERROR && !device.measurement_valid); return true; }
static bool test_scratch_crc(void) { TlDs18b20Rom r = make_rom(6); TlDs18b20Device d; CHECK(begin()); CHECK(tl_onewire_fake_add(&r,400)); CHECK(until_valid(&r,2500)); CHECK(tl_onewire_fake_set_scratchpad_crc(&r,false)); now_ms += 1200; for(uint32_t n=0;n<500;++n){ if(tl_ds18b20_find_device(&service,&r,&d) && d.status==TL_DS18B20_STATUS_SCRATCHPAD_CRC_ERROR) break; poll_once(); } CHECK(d.status==TL_DS18B20_STATUS_SCRATCHPAD_CRC_ERROR && !d.measurement_valid); return true; }
static bool test_decode(void) { uint8_t p[9]={0}; int16_t t; p[0]=0x91; p[1]=0x01; p[8]=tl_ds18b20_crc8(p,8); CHECK(tl_ds18b20_decode_temperature(p,&t) && t==2506); p[0]=0x5E; p[1]=0xFF; p[8]=tl_ds18b20_crc8(p,8); CHECK(tl_ds18b20_decode_temperature(p,&t) && t==-1013); return true; }
static bool test_bounds(void) { uint8_t p[9]={0}; int16_t t; p[0]=0x90;p[1]=0xFC;p[8]=tl_ds18b20_crc8(p,8); CHECK(tl_ds18b20_decode_temperature(p,&t)&&t==-5500); p[0]=0xD0;p[1]=0x07;p[8]=tl_ds18b20_crc8(p,8); CHECK(tl_ds18b20_decode_temperature(p,&t)&&t==12500); p[0]=0xD1;p[1]=0x07;p[8]=tl_ds18b20_crc8(p,8); CHECK(!tl_ds18b20_decode_temperature(p,&t)); return true; }
static bool test_85(void) { TlDs18b20Rom r=make_rom(7); TlDs18b20Device d; CHECK(begin()); CHECK(tl_onewire_fake_add(&r,0x0550)); CHECK(until_discovery(1)); for(uint32_t n=0;n<70;++n) poll_once(); CHECK(tl_ds18b20_find_device(&service,&r,&d) && !d.measurement_valid); CHECK(until_valid(&r,8500)); return true; }
static bool test_timeout(void) { TlDs18b20Rom r=make_rom(8); TlDs18b20Diagnostics d; CHECK(begin()); CHECK(tl_onewire_fake_add(&r,400)); CHECK(until_discovery(1)); for(uint32_t n=0;n<5;++n) poll_once(); now_ms += 900; poll_once(); tl_ds18b20_get_diagnostics(&service,&d); CHECK(d.conversion_timeouts == 1U); return true; }
static bool test_wrap(void) { TlDs18b20Rom r=make_rom(9); TlOneWireBus b; now_ms=UINT32_MAX-200U; tl_onewire_fake_reset(); b=tl_onewire_fake_bus(); CHECK(tl_onewire_fake_add(&r,400)); CHECK(tl_ds18b20_init(&service,&b,NULL,now_ms)); CHECK(until_discovery(1)); CHECK(until_valid(&r,2500)); return true; }
static bool test_reconnect(void) { TlDs18b20Rom r=make_rom(10); TlDs18b20Device d; CHECK(begin()); CHECK(tl_onewire_fake_add(&r,400)); CHECK(until_valid(&r,2500)); CHECK(tl_onewire_fake_set_connected(&r,false)); tl_ds18b20_request_discovery(&service); CHECK(until_discovery(2)); CHECK(tl_ds18b20_find_device(&service,&r,&d)&&!d.present); CHECK(tl_onewire_fake_set_connected(&r,true)); tl_ds18b20_request_discovery(&service); CHECK(until_discovery(3)); CHECK(until_valid(&r,2500)); return true; }
static bool test_no_overlap(void) { TlDs18b20Rom r=make_rom(11); CHECK(begin()); CHECK(tl_onewire_fake_add(&r,400)); CHECK(until_discovery(1)); for(uint32_t n=0;n<60;++n) poll_once(); CHECK(tl_onewire_fake_convert_count()==1U); return true; }
static void cycle_conversion_ready(void *context, uint32_t ready_ms) {
    (void)context;
    cycle_trace.ready_ms = ready_ms;
    ++cycle_trace.conversion_complete_count;
}
static void cycle_device_read(void *context, const TlDs18b20Rom *rom, bool success) {
    (void)context;
    (void)rom;
    ++cycle_trace.read_count;
    if (success) ++cycle_trace.successful_reads;
}
static void cycle_finished(void *context, bool conversion_completed) {
    (void)context;
    ++cycle_trace.finished_count;
    cycle_trace.finished_conversion = conversion_completed;
}
static bool test_common_conversion_cycle_timestamp(void) {
    TlDs18b20Rom first = make_rom(30U), second = make_rom(31U);
    TlDs18b20Device first_device, second_device;

    CHECK(begin());
    memset(&cycle_trace, 0, sizeof(cycle_trace));
    CHECK(tl_onewire_fake_add(&first, 400));
    CHECK(tl_onewire_fake_add(&second, 384));
    tl_ds18b20_set_cycle_callbacks(&service, cycle_conversion_ready,
                                   cycle_device_read, cycle_finished, NULL);
    for (uint32_t n = 0U; n < 4000U && cycle_trace.finished_count == 0U; ++n) {
        poll_once();
    }
    CHECK(cycle_trace.conversion_complete_count == 1U);
    CHECK(cycle_trace.read_count == 2U && cycle_trace.successful_reads == 2U);
    CHECK(cycle_trace.finished_count == 1U && cycle_trace.finished_conversion);
    CHECK(tl_ds18b20_find_device(&service, &first, &first_device));
    CHECK(tl_ds18b20_find_device(&service, &second, &second_device));
    CHECK(first_device.measurement_valid && second_device.measurement_valid);
    CHECK(first_device.measurement_timestamp_ms == cycle_trace.ready_ms);
    CHECK(second_device.measurement_timestamp_ms == cycle_trace.ready_ms);
    return true;
}
static bool test_persistence_pause(void) {
    TlDs18b20Rom r = make_rom(18U); TlDs18b20Device before, after;
    TlDs18b20Diagnostics diagnostics;
    CHECK(begin()); CHECK(tl_onewire_fake_add(&r, 400)); CHECK(until_valid(&r, 2500));
    for (uint32_t n = 0U; n < 20U && service.state != TL_DS18B20_IDLE; ++n) poll_once();
    CHECK(service.state == TL_DS18B20_IDLE);
    CHECK(tl_ds18b20_find_device(&service, &r, &before));
    CHECK(tl_ds18b20_pause_for_persistence(&service));
    CHECK(!tl_ds18b20_is_idle(&service));
    now_ms += 3000U;
    for (uint8_t n = 0U; n < 4U; ++n) tl_ds18b20_poll(&service, now_ms);
    CHECK(tl_ds18b20_find_device(&service, &r, &after));
    CHECK(after.measurement_timestamp_ms == before.measurement_timestamp_ms);
    CHECK(tl_onewire_fake_convert_count() == 1U);
    tl_ds18b20_resume_after_persistence(&service, now_ms);
    CHECK(tl_ds18b20_is_idle(&service));
    CHECK(until_updated(&r, 2500, before.measurement_timestamp_ms));
    tl_ds18b20_get_diagnostics(&service, &diagnostics);
    CHECK(diagnostics.controlled_pause_count == 1U);
    for (uint32_t n = 0U; n < 500U && service.state == TL_DS18B20_IDLE; ++n) poll_once();
    CHECK(service.state != TL_DS18B20_IDLE);
    CHECK(!tl_ds18b20_pause_for_persistence(&service));
    /* A pending save request does not interrupt Search/Convert/Read.  It
       holds the service at the next IDLE boundary and then prevents a new
       cycle from changing temperatures or freshness. */
    tl_ds18b20_request_persistence_pause(&service);
    for (uint32_t n = 0U; n < 1000U && !tl_ds18b20_is_persistence_paused(&service); ++n) poll_once();
    CHECK(tl_ds18b20_is_persistence_paused(&service));
    CHECK(service.state == TL_DS18B20_IDLE);
    tl_ds18b20_resume_after_persistence(&service, now_ms);
    CHECK(!tl_ds18b20_is_persistence_paused(&service));
    return true;
}
static bool test_timestamp(void) { TlDs18b20Rom r=make_rom(12); TlDs18b20Device before,after; CHECK(begin()); CHECK(tl_onewire_fake_add(&r,400)); CHECK(until_valid(&r,2500)); CHECK(tl_ds18b20_find_device(&service,&r,&before)); CHECK(tl_onewire_fake_set_scratchpad_crc(&r,false)); now_ms+=1200; for(uint32_t n=0;n<500;++n){ poll_once(); if(tl_ds18b20_find_device(&service,&r,&after)&&after.status==TL_DS18B20_STATUS_SCRATCHPAD_CRC_ERROR) break; } CHECK(after.measurement_timestamp_ms==before.measurement_timestamp_ms && after.has_valid_measurement && !after.measurement_valid); return true; }
static bool test_cycle_statistics(void) { TlDs18b20Diagnostics d; TlDs18b20Rom r=make_rom(13); CHECK(begin()); CHECK(tl_onewire_fake_add(&r,400)); CHECK(until_valid(&r,2500)); for (uint8_t n=0U;n<3U;++n) poll_once(); tl_ds18b20_get_diagnostics(&service,&d); CHECK(d.measurement_cycles_started >= 1U && d.measurement_cycles_completed >= 1U && d.measurement_cycles_failed == 0U); CHECK(d.minimum_cycle_duration_ms >= TL_DS18B20_DEFAULT_CONVERSION_TIME_MS && d.maximum_cycle_duration_ms >= d.minimum_cycle_duration_ms && d.total_cycle_duration_ms >= d.last_cycle_duration_ms); return true; }
static bool test_temperature_extrema(void) {
    TlDs18b20Rom first = make_rom(14U), second = make_rom(15U);
    TlDs18b20Device first_device, second_device, saved;
    TlDs18b20Device swap;
    TlDs18b20Diagnostics diagnostics;
    uint32_t discovery_cycles;

    CHECK(begin());
    CHECK(tl_onewire_fake_add(&first, 400));
    CHECK(tl_onewire_fake_add(&second, -160));
    CHECK(until_valid(&first, 2500));
    CHECK(until_valid(&second, -1000));
    CHECK(tl_ds18b20_find_device(&service, &first, &first_device));
    CHECK(first_device.temperature_statistics.valid);
    CHECK(first_device.temperature_statistics.minimum_temperature_x100 == 2500);
    CHECK(first_device.temperature_statistics.maximum_temperature_x100 == 2500);
    CHECK(first_device.temperature_statistics.minimum_timestamp_ms == first_device.measurement_timestamp_ms);
    CHECK(first_device.temperature_statistics.maximum_timestamp_ms == first_device.measurement_timestamp_ms);

    CHECK(tl_onewire_fake_set_temperature(&first, 560));
    CHECK(until_updated(&first, 3500, first_device.measurement_timestamp_ms));
    CHECK(tl_ds18b20_find_device(&service, &first, &first_device));
    CHECK(first_device.temperature_statistics.minimum_temperature_x100 == 2500);
    CHECK(first_device.temperature_statistics.maximum_temperature_x100 == 3500);

    CHECK(tl_onewire_fake_set_temperature(&first, 240));
    CHECK(until_updated(&first, 1500, first_device.measurement_timestamp_ms));
    CHECK(tl_ds18b20_find_device(&service, &first, &first_device));
    CHECK(first_device.temperature_statistics.minimum_temperature_x100 == 1500);
    CHECK(first_device.temperature_statistics.maximum_temperature_x100 == 3500);

    CHECK(tl_onewire_fake_set_temperature(&first, -160));
    CHECK(until_updated(&first, -1000, first_device.measurement_timestamp_ms));
    CHECK(tl_ds18b20_find_device(&service, &first, &first_device));
    CHECK(first_device.temperature_statistics.minimum_temperature_x100 == -1000);
    CHECK(first_device.temperature_statistics.maximum_temperature_x100 == 3500);

    saved = first_device;
    CHECK(tl_onewire_fake_set_temperature(&first, 640));
    CHECK(tl_onewire_fake_set_scratchpad_crc(&first, false));
    now_ms += 1200U;
    for (uint32_t n = 0U; n < 500U; ++n) { if (tl_ds18b20_find_device(&service, &first, &first_device) && first_device.status == TL_DS18B20_STATUS_SCRATCHPAD_CRC_ERROR) break; poll_once(); }
    CHECK(first_device.status == TL_DS18B20_STATUS_SCRATCHPAD_CRC_ERROR);
    CHECK(memcmp(&first_device.temperature_statistics, &saved.temperature_statistics, sizeof(saved.temperature_statistics)) == 0);
    CHECK(tl_onewire_fake_set_scratchpad_crc(&first, true));

    for (uint32_t n = 0U; n < 500U && service.state != TL_DS18B20_CONVERTING; ++n) poll_once();
    CHECK(service.state == TL_DS18B20_CONVERTING);
    now_ms += TL_DS18B20_DEFAULT_CONVERSION_TIMEOUT_MS + 1U;
    poll_once();
    CHECK(tl_ds18b20_find_device(&service, &first, &first_device));
    tl_ds18b20_get_diagnostics(&service, &diagnostics);
    CHECK(diagnostics.conversion_timeouts > 0U);
    CHECK(memcmp(&first_device.temperature_statistics, &saved.temperature_statistics, sizeof(saved.temperature_statistics)) == 0);

    swap = service.devices[0];
    service.devices[0] = service.devices[1];
    service.devices[1] = swap;
    CHECK(tl_ds18b20_find_device(&service, &first, &first_device));
    CHECK(tl_ds18b20_find_device(&service, &second, &second_device));
    CHECK(first_device.temperature_statistics.maximum_temperature_x100 == 3500);
    CHECK(second_device.temperature_statistics.minimum_temperature_x100 == -1000);
    CHECK(tl_onewire_fake_set_temperature(&first, 720));
    CHECK(tl_onewire_fake_set_temperature(&second, -320));
    CHECK(until_updated(&first, 4500, first_device.measurement_timestamp_ms));
    CHECK(until_updated(&second, -2000, second_device.measurement_timestamp_ms));
    CHECK(tl_ds18b20_find_device(&service, &first, &first_device));
    CHECK(tl_ds18b20_find_device(&service, &second, &second_device));
    CHECK(first_device.temperature_statistics.minimum_temperature_x100 == -1000);
    CHECK(first_device.temperature_statistics.maximum_temperature_x100 == 4500);
    CHECK(second_device.temperature_statistics.minimum_temperature_x100 == -2000);
    CHECK(second_device.temperature_statistics.maximum_temperature_x100 == -1000);

    tl_ds18b20_get_diagnostics(&service, &diagnostics);
    discovery_cycles = diagnostics.completed_discovery_cycles;
    CHECK(tl_onewire_fake_set_connected(&first, false));
    tl_ds18b20_request_discovery(&service);
    CHECK(until_discovery(discovery_cycles + 1U));
    CHECK(tl_ds18b20_find_device(&service, &first, &first_device));
    CHECK(!first_device.present && first_device.temperature_statistics.valid);
    CHECK(tl_onewire_fake_set_connected(&first, true));
    tl_ds18b20_request_discovery(&service);
    CHECK(until_discovery(discovery_cycles + 2U));
    CHECK(until_valid(&first, 4500));
    CHECK(tl_ds18b20_find_device(&service, &first, &first_device));
    CHECK(first_device.temperature_statistics.minimum_temperature_x100 == -1000);
    CHECK(first_device.temperature_statistics.maximum_temperature_x100 == 4500);

    tl_ds18b20_reset_temperature_statistics(&service);
    CHECK(tl_ds18b20_find_device(&service, &first, &first_device));
    CHECK(tl_ds18b20_find_device(&service, &second, &second_device));
    CHECK(!first_device.temperature_statistics.valid && !second_device.temperature_statistics.valid);
    CHECK(tl_onewire_fake_set_temperature(&first, 0));
    CHECK(until_updated(&first, 0, first_device.measurement_timestamp_ms));
    CHECK(tl_ds18b20_find_device(&service, &first, &first_device));
    CHECK(first_device.temperature_statistics.valid);
    CHECK(first_device.temperature_statistics.minimum_temperature_x100 == 0);
    CHECK(first_device.temperature_statistics.maximum_temperature_x100 == 0);
    return true;
}

static bool test_diagnostic_reset_request(void) {
    TlDs18b20Rom first = make_rom(16U), second = make_rom(17U);
    TlDs18b20Device first_before, first_after, second_before, second_after;
    TlDs18b20Diagnostics diagnostics_before, diagnostics_after;

    CHECK(begin());
    tl_diag_reset_request = 0U;
    tl_diag_reset_ack_count = 0U;
    CHECK(tl_onewire_fake_add(&first, 400));
    CHECK(tl_onewire_fake_add(&second, 384));
    CHECK(until_valid(&first, 2500));
    CHECK(until_valid(&second, 2400));
    CHECK(tl_ds18b20_find_device(&service, &first, &first_before));
    CHECK(tl_ds18b20_find_device(&service, &second, &second_before));
    CHECK(first_before.temperature_statistics.valid);
    CHECK(second_before.temperature_statistics.valid);
    tl_ds18b20_get_diagnostics(&service, &diagnostics_before);

    tl_app_process_diagnostic_requests(&service);
    CHECK(tl_diag_reset_request == 0U);
    CHECK(tl_diag_reset_ack_count == 0U);
    CHECK(tl_ds18b20_find_device(&service, &first, &first_after));
    CHECK(first_after.temperature_statistics.valid);

    for (uint32_t n = 0U; n < 500U && service.state != TL_DS18B20_CONVERTING;
         ++n) {
        poll_once();
    }
    CHECK(service.state == TL_DS18B20_CONVERTING);
    tl_diag_reset_request = 1U;
    tl_app_process_diagnostic_requests(&service);
    CHECK(tl_diag_reset_request == 0U);
    CHECK(tl_diag_reset_ack_count == 1U);
    CHECK(service.state == TL_DS18B20_CONVERTING);
    CHECK(tl_ds18b20_find_device(&service, &first, &first_after));
    CHECK(tl_ds18b20_find_device(&service, &second, &second_after));
    CHECK(memcmp(first_after.rom.bytes, first_before.rom.bytes,
                 TL_DS18B20_ROM_SIZE) == 0);
    CHECK(memcmp(second_after.rom.bytes, second_before.rom.bytes,
                 TL_DS18B20_ROM_SIZE) == 0);
    CHECK(first_after.temperature_x100 == first_before.temperature_x100);
    CHECK(second_after.temperature_x100 == second_before.temperature_x100);
    CHECK(!first_after.temperature_statistics.valid);
    CHECK(!second_after.temperature_statistics.valid);
    tl_ds18b20_get_diagnostics(&service, &diagnostics_after);
    CHECK(diagnostics_after.measurement_cycles_started ==
          diagnostics_before.measurement_cycles_started + 1U);

    CHECK(until_updated(&first, 2500, first_before.measurement_timestamp_ms));
    CHECK(tl_ds18b20_find_device(&service, &first, &first_after));
    CHECK(first_after.temperature_statistics.valid);
    CHECK(first_after.temperature_statistics.minimum_temperature_x100 == 2500);
    CHECK(first_after.temperature_statistics.maximum_temperature_x100 == 2500);
    CHECK(first_after.temperature_statistics.minimum_timestamp_ms ==
          first_after.measurement_timestamp_ms);
    CHECK(first_after.temperature_statistics.maximum_timestamp_ms ==
          first_after.measurement_timestamp_ms);

    tl_diag_reset_request = 1U;
    tl_app_process_diagnostic_requests(&service);
    CHECK(tl_diag_reset_request == 0U);
    CHECK(tl_diag_reset_ack_count == 2U);
    CHECK(tl_ds18b20_find_device(&service, &first, &first_after));
    CHECK(!first_after.temperature_statistics.valid);
    return true;
}

typedef bool (*Test)(void); typedef struct { const char *name; Test run; } Case;
int main(void) { static const Case cases[]={ {"crc",test_crc},{"bad rom crc",test_bad_rom_crc},{"one",test_one},{"many",test_many},{"ten",test_ten},{"eleven",test_eleven},{"none",test_none},{"presence",test_presence_error},{"scratchpad crc",test_scratch_crc},{"decode",test_decode},{"bounds",test_bounds},{"initial 85",test_85},{"timeout",test_timeout},{"wrap",test_wrap},{"reconnect",test_reconnect},{"no overlap",test_no_overlap},{"common conversion timestamp",test_common_conversion_cycle_timestamp},{"persistence pause",test_persistence_pause},{"timestamp",test_timestamp},{"cycle statistics",test_cycle_statistics},{"temperature extrema",test_temperature_extrema},{"diagnostic reset request",test_diagnostic_reset_request} }; for(uint8_t n=0;n<sizeof(cases)/sizeof(cases[0]);++n){ if(!cases[n].run()){printf("FAIL %s\n",cases[n].name);return 1;} printf("PASS %s\n",cases[n].name);} return 0; }
