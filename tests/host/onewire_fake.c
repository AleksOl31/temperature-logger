#include "onewire_fake.h"

#include <string.h>

enum {
    TL_FAKE_MAX_DEVICES = 11U,
    TL_CMD_SEARCH_ROM = 0xF0U,
    TL_CMD_MATCH_ROM = 0x55U,
    TL_CMD_SKIP_ROM = 0xCCU,
    TL_CMD_CONVERT_T = 0x44U,
    TL_CMD_READ_SCRATCHPAD = 0xBEU
};

typedef struct {
    TlDs18b20Rom rom;
    int16_t raw_temperature;
    bool connected;
    bool scratchpad_crc_valid;
} TlFakeDevice;

typedef enum {
    TL_FAKE_COMMAND,
    TL_FAKE_SEARCH,
    TL_FAKE_MATCH,
    TL_FAKE_FUNCTION,
    TL_FAKE_SCRATCHPAD
} TlFakeMode;

static TlFakeDevice devices[TL_FAKE_MAX_DEVICES];
static bool active[TL_FAKE_MAX_DEVICES];
static bool selected[TL_FAKE_MAX_DEVICES];
static uint8_t device_count;
static uint8_t search_bit;
static uint8_t search_phase;
static uint8_t byte_value;
static uint8_t byte_bit;
static uint8_t match_rom[TL_DS18B20_ROM_SIZE];
static uint8_t match_length;
static uint8_t scratchpad[TL_DS18B20_SCRATCHPAD_SIZE];
static uint8_t scratchpad_bit;
static bool forced_reset_failure;
static uint32_t convert_count;
static TlFakeMode mode;

static bool tl_fake_rom_equal(const TlDs18b20Rom *left, const TlDs18b20Rom *right) {
    return memcmp(left->bytes, right->bytes, TL_DS18B20_ROM_SIZE) == 0;
}

static bool tl_fake_rom_bit(const TlDs18b20Rom *rom, uint8_t bit) {
    return (rom->bytes[bit / 8U] & (uint8_t)(1U << (bit % 8U))) != 0U;
}

static void tl_fake_prepare_scratchpad(void) {
    int8_t source = -1;
    memset(scratchpad, 0xFF, sizeof(scratchpad));
    for (uint8_t index = 0U; index < device_count; ++index) {
        if (selected[index] && devices[index].connected) {
            source = (int8_t)index;
            break;
        }
    }
    if (source >= 0) {
        const TlFakeDevice *device = &devices[(uint8_t)source];
        scratchpad[0] = (uint8_t)device->raw_temperature;
        scratchpad[1] = (uint8_t)((uint16_t)device->raw_temperature >> 8U);
        scratchpad[2] = 0x4BU;
        scratchpad[3] = 0x46U;
        scratchpad[4] = 0x7FU;
        scratchpad[5] = 0xFFU;
        scratchpad[6] = 0x0CU;
        scratchpad[7] = 0x10U;
        scratchpad[8] = tl_ds18b20_crc8(scratchpad, 8U);
        if (!device->scratchpad_crc_valid) {
            scratchpad[8] ^= 1U;
        }
    }
    scratchpad_bit = 0U;
}

static void tl_fake_process_byte(uint8_t value) {
    if (mode == TL_FAKE_MATCH) {
        match_rom[match_length++] = value;
        if (match_length == TL_DS18B20_ROM_SIZE) {
            for (uint8_t index = 0U; index < device_count; ++index) {
                selected[index] = devices[index].connected &&
                    memcmp(devices[index].rom.bytes, match_rom, TL_DS18B20_ROM_SIZE) == 0;
            }
            mode = TL_FAKE_FUNCTION;
        }
        return;
    }
    if (mode == TL_FAKE_FUNCTION) {
        if (value == TL_CMD_CONVERT_T) {
            ++convert_count;
            mode = TL_FAKE_COMMAND;
        } else if (value == TL_CMD_READ_SCRATCHPAD) {
            tl_fake_prepare_scratchpad();
            mode = TL_FAKE_SCRATCHPAD;
        }
        return;
    }
    if (mode != TL_FAKE_COMMAND) {
        return;
    }
    if (value == TL_CMD_SEARCH_ROM) {
        for (uint8_t index = 0U; index < device_count; ++index) {
            active[index] = devices[index].connected;
        }
        search_bit = 0U;
        search_phase = 0U;
        mode = TL_FAKE_SEARCH;
    } else if (value == TL_CMD_MATCH_ROM) {
        match_length = 0U;
        mode = TL_FAKE_MATCH;
    } else if (value == TL_CMD_SKIP_ROM) {
        for (uint8_t index = 0U; index < device_count; ++index) {
            selected[index] = devices[index].connected;
        }
        mode = TL_FAKE_FUNCTION;
    }
}

static bool tl_fake_reset_bus(void *context) {
    bool present = false;
    (void)context;
    memset(selected, 0, sizeof(selected));
    for (uint8_t index = 0U; index < device_count; ++index) {
        present = present || devices[index].connected;
    }
    byte_value = 0U;
    byte_bit = 0U;
    mode = TL_FAKE_COMMAND;
    return present && !forced_reset_failure;
}

static void tl_fake_write_bit(void *context, bool bit) {
    (void)context;
    if (mode == TL_FAKE_SEARCH && search_phase == 2U) {
        for (uint8_t index = 0U; index < device_count; ++index) {
            if (active[index] && tl_fake_rom_bit(&devices[index].rom, search_bit) != bit) {
                active[index] = false;
            }
        }
        ++search_bit;
        search_phase = 0U;
        return;
    }
    if (bit) {
        byte_value |= (uint8_t)(1U << byte_bit);
    }
    ++byte_bit;
    if (byte_bit == 8U) {
        tl_fake_process_byte(byte_value);
        byte_value = 0U;
        byte_bit = 0U;
    }
}

static bool tl_fake_read_bit(void *context) {
    bool any_zero = false;
    bool any_one = false;
    (void)context;
    if (mode == TL_FAKE_SCRATCHPAD) {
        bool bit = (scratchpad[scratchpad_bit / 8U] &
                    (uint8_t)(1U << (scratchpad_bit % 8U))) != 0U;
        if (scratchpad_bit < TL_DS18B20_SCRATCHPAD_SIZE * 8U - 1U) {
            ++scratchpad_bit;
        }
        return bit;
    }
    if (mode != TL_FAKE_SEARCH || search_phase > 1U) {
        return true;
    }
    for (uint8_t index = 0U; index < device_count; ++index) {
        if (active[index]) {
            if (tl_fake_rom_bit(&devices[index].rom, search_bit)) any_one = true;
            else any_zero = true;
        }
    }
    if (search_phase++ == 0U) return !any_zero;
    return !any_one;
}

void tl_onewire_fake_reset(void) {
    memset(devices, 0, sizeof(devices));
    memset(active, 0, sizeof(active));
    memset(selected, 0, sizeof(selected));
    device_count = 0U;
    search_bit = 0U;
    search_phase = 0U;
    byte_value = 0U;
    byte_bit = 0U;
    match_length = 0U;
    forced_reset_failure = false;
    convert_count = 0U;
    mode = TL_FAKE_COMMAND;
}

TlOneWireBus tl_onewire_fake_bus(void) {
    TlOneWireBus bus = { NULL, tl_fake_reset_bus, tl_fake_write_bit, tl_fake_read_bit };
    return bus;
}

bool tl_onewire_fake_add(const TlDs18b20Rom *rom, int16_t raw_temperature) {
    if (rom == NULL || device_count >= TL_FAKE_MAX_DEVICES) return false;
    devices[device_count].rom = *rom;
    devices[device_count].raw_temperature = raw_temperature;
    devices[device_count].connected = true;
    devices[device_count].scratchpad_crc_valid = true;
    ++device_count;
    return true;
}

bool tl_onewire_fake_set_temperature(const TlDs18b20Rom *rom,
                                     int16_t raw_temperature) {
    for (uint8_t index = 0U; index < device_count; ++index) {
        if (tl_fake_rom_equal(&devices[index].rom, rom)) {
            devices[index].raw_temperature = raw_temperature;
            return true;
        }
    }
    return false;
}

bool tl_onewire_fake_set_connected(const TlDs18b20Rom *rom, bool connected) {
    for (uint8_t index = 0U; index < device_count; ++index) {
        if (tl_fake_rom_equal(&devices[index].rom, rom)) {
            devices[index].connected = connected;
            return true;
        }
    }
    return false;
}

bool tl_onewire_fake_set_scratchpad_crc(const TlDs18b20Rom *rom, bool valid) {
    for (uint8_t index = 0U; index < device_count; ++index) {
        if (tl_fake_rom_equal(&devices[index].rom, rom)) {
            devices[index].scratchpad_crc_valid = valid;
            return true;
        }
    }
    return false;
}

void tl_onewire_fake_force_reset_failure(bool enabled) { forced_reset_failure = enabled; }
uint32_t tl_onewire_fake_convert_count(void) { return convert_count; }
