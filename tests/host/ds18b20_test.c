#include "ds18b20.h"
#include "onewire_fake.h"

#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #x); return false; } } while (0)

static uint32_t now_ms;
static TlDs18b20Service service;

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
static bool test_timestamp(void) { TlDs18b20Rom r=make_rom(12); TlDs18b20Device before,after; CHECK(begin()); CHECK(tl_onewire_fake_add(&r,400)); CHECK(until_valid(&r,2500)); CHECK(tl_ds18b20_find_device(&service,&r,&before)); CHECK(tl_onewire_fake_set_scratchpad_crc(&r,false)); now_ms+=1200; for(uint32_t n=0;n<500;++n){ poll_once(); if(tl_ds18b20_find_device(&service,&r,&after)&&after.status==TL_DS18B20_STATUS_SCRATCHPAD_CRC_ERROR) break; } CHECK(after.measurement_timestamp_ms==before.measurement_timestamp_ms && after.has_valid_measurement && !after.measurement_valid); return true; }

typedef bool (*Test)(void); typedef struct { const char *name; Test run; } Case;
int main(void) { static const Case cases[]={ {"crc",test_crc},{"bad rom crc",test_bad_rom_crc},{"one",test_one},{"many",test_many},{"ten",test_ten},{"eleven",test_eleven},{"none",test_none},{"presence",test_presence_error},{"scratchpad crc",test_scratch_crc},{"decode",test_decode},{"bounds",test_bounds},{"initial 85",test_85},{"timeout",test_timeout},{"wrap",test_wrap},{"reconnect",test_reconnect},{"no overlap",test_no_overlap},{"timestamp",test_timestamp} }; for(uint8_t n=0;n<sizeof(cases)/sizeof(cases[0]);++n){ if(!cases[n].run()){printf("FAIL %s\n",cases[n].name);return 1;} printf("PASS %s\n",cases[n].name);} return 0; }
