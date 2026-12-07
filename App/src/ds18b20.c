#include "ds18b20.h"

#include <string.h>

enum {
    TL_DS18B20_FAMILY_CODE = 0x28U,
    TL_DS18B20_CMD_SEARCH_ROM = 0xF0U,
    TL_DS18B20_CMD_MATCH_ROM = 0x55U,
    TL_DS18B20_CMD_SKIP_ROM = 0xCCU,
    TL_DS18B20_CMD_CONVERT_T = 0x44U,
    TL_DS18B20_CMD_READ_SCRATCHPAD = 0xBEU
};

static bool tl_ds18b20_time_reached(uint32_t now_ms, uint32_t deadline_ms) {
    return (int32_t)(now_ms - deadline_ms) >= 0;
}

static bool tl_ds18b20_rom_equal(const TlDs18b20Rom *left,
                                  const TlDs18b20Rom *right) {
    return memcmp(left->bytes, right->bytes, TL_DS18B20_ROM_SIZE) == 0;
}

static int8_t tl_ds18b20_find_slot(const TlDs18b20Service *service,
                                   const TlDs18b20Rom *rom) {
    for (uint8_t slot = 0U; slot < TL_DS18B20_MAX_DEVICES; ++slot) {
        if (service->devices[slot].registered) {
            if (tl_ds18b20_rom_equal(&service->devices[slot].rom, rom)) {
                return (int8_t)slot;
            }
        }
    }
    return -1;
}

static void tl_ds18b20_update_temperature_statistics(
    TlDs18b20Device *device, int16_t temperature_x100, uint32_t now_ms) {
    TlDs18b20TemperatureStatistics *statistics = &device->temperature_statistics;

    if (!statistics->valid) {
        statistics->minimum_temperature_x100 = temperature_x100;
        statistics->maximum_temperature_x100 = temperature_x100;
        statistics->minimum_timestamp_ms = now_ms;
        statistics->maximum_timestamp_ms = now_ms;
        statistics->valid = true;
        return;
    }
    if (temperature_x100 < statistics->minimum_temperature_x100) {
        statistics->minimum_temperature_x100 = temperature_x100;
        statistics->minimum_timestamp_ms = now_ms;
    }
    if (temperature_x100 > statistics->maximum_temperature_x100) {
        statistics->maximum_temperature_x100 = temperature_x100;
        statistics->maximum_timestamp_ms = now_ms;
    }
}

TlDs18b20Config tl_ds18b20_default_config(void) {
    TlDs18b20Config config = {
        .sample_period_ms = TL_DS18B20_DEFAULT_SAMPLE_PERIOD_MS,
        .conversion_time_ms = TL_DS18B20_DEFAULT_CONVERSION_TIME_MS,
        .conversion_timeout_ms = TL_DS18B20_DEFAULT_CONVERSION_TIMEOUT_MS,
        .discovery_period_ms = TL_DS18B20_DEFAULT_DISCOVERY_PERIOD_MS,
        .discovery_retry_ms = 500U,
        .search_bits_per_poll = 4U,
    };
    return config;
}

uint8_t tl_ds18b20_crc8(const uint8_t *data, uint8_t length) {
    uint8_t crc = 0U;

    if (data == NULL) {
        return 0U;
    }
    while (length-- != 0U) {
        uint8_t value = *data++;
        for (uint8_t bit = 0U; bit < 8U; ++bit) {
            uint8_t mix = (uint8_t)((crc ^ value) & 1U);
            crc >>= 1U;
            if (mix != 0U) {
                crc ^= 0x8CU;
            }
            value >>= 1U;
        }
    }
    return crc;
}

bool tl_ds18b20_rom_is_valid(const TlDs18b20Rom *rom) {
    return rom != NULL && rom->bytes[0] == TL_DS18B20_FAMILY_CODE &&
           tl_ds18b20_crc8(rom->bytes, TL_DS18B20_ROM_SIZE - 1U) ==
               rom->bytes[TL_DS18B20_ROM_SIZE - 1U];
}

bool tl_ds18b20_decode_temperature(const uint8_t scratchpad[TL_DS18B20_SCRATCHPAD_SIZE],
                                   int16_t *temperature_x100) {
    int16_t raw;
    int32_t scaled;

    if (scratchpad == NULL || temperature_x100 == NULL ||
        tl_ds18b20_crc8(scratchpad, TL_DS18B20_SCRATCHPAD_SIZE - 1U) !=
            scratchpad[TL_DS18B20_SCRATCHPAD_SIZE - 1U]) {
        return false;
    }
    raw = (int16_t)(((uint16_t)scratchpad[1] << 8U) | scratchpad[0]);
    scaled = (int32_t)raw * 100;
    scaled = scaled >= 0 ? (scaled + 8) / 16 : (scaled - 8) / 16;
    if (scaled < -5500 || scaled > 12500) {
        return false;
    }
    *temperature_x100 = (int16_t)scaled;
    return true;
}

static void tl_ds18b20_invalidate_present(TlDs18b20Service *service,
                                          TlDs18b20Status status) {
    for (uint8_t slot = 0U; slot < TL_DS18B20_MAX_DEVICES; ++slot) {
        TlDs18b20Device *device = &service->devices[slot];
        if (device->present) {
            device->measurement_valid = false;
            device->status = status;
        }
    }
}

static void tl_ds18b20_add_discovered(TlDs18b20Service *service,
                                      const TlDs18b20Rom *rom) {
    for (uint8_t index = 0U; index < service->discovered_count; ++index) {
        if (tl_ds18b20_rom_equal(&service->discovered[index], rom)) {
            return;
        }
    }
    if (service->discovered_count < TL_DS18B20_MAX_DEVICES) {
        service->discovered[service->discovered_count++] = *rom;
    } else {
        service->discovered_overflow = true;
    }
}

static int8_t tl_ds18b20_find_empty_slot(const TlDs18b20Service *service) {
    for (uint8_t slot = 0U; slot < TL_DS18B20_MAX_DEVICES; ++slot) {
        const TlDs18b20Device *device = &service->devices[slot];
        if (!device->registered) {
            return (int8_t)slot;
        }
    }
    return -1;
}

static void tl_ds18b20_apply_discovery(TlDs18b20Service *service) {
    for (uint8_t slot = 0U; slot < TL_DS18B20_MAX_DEVICES; ++slot) {
        TlDs18b20Device *device = &service->devices[slot];
        if (device->present) {
            device->present = false;
            device->measurement_valid = false;
            device->status = TL_DS18B20_STATUS_NOT_PRESENT;
        }
    }

    for (uint8_t index = 0U; index < service->discovered_count; ++index) {
        int8_t slot = tl_ds18b20_find_slot(service, &service->discovered[index]);
        if (slot < 0) {
            slot = tl_ds18b20_find_empty_slot(service);
        }
        if (slot < 0) {
            service->discovered_overflow = true;
            continue;
        }
        if (!service->devices[(uint8_t)slot].registered) {
            memset(&service->devices[(uint8_t)slot], 0, sizeof(service->devices[0]));
            service->devices[(uint8_t)slot].rom = service->discovered[index];
            service->devices[(uint8_t)slot].registered = true;
        }
        service->devices[(uint8_t)slot].present = true;
        service->devices[(uint8_t)slot].measurement_valid = false;
        service->devices[(uint8_t)slot].status = TL_DS18B20_STATUS_NONE;
    }

    service->diagnostics.device_limit_exceeded = service->discovered_overflow;
    if (service->discovered_overflow) {
        ++service->diagnostics.overflow_events;
    }
}

static void tl_ds18b20_finish_discovery(TlDs18b20Service *service,
                                        uint32_t now_ms) {
    tl_ds18b20_apply_discovery(service);
    ++service->diagnostics.completed_discovery_cycles;
    service->state = TL_DS18B20_IDLE;
    service->next_discovery_ms = now_ms + service->config.discovery_period_ms;
    service->next_sample_ms = now_ms;
}

static void tl_ds18b20_abort_discovery(TlDs18b20Service *service,
                                       uint32_t now_ms) {
    ++service->diagnostics.bus_errors;
    service->state = TL_DS18B20_IDLE;
    service->next_discovery_ms = now_ms + service->config.discovery_retry_ms;
}

static void tl_ds18b20_start_discovery(TlDs18b20Service *service) {
    memset(&service->search, 0, sizeof(service->search));
    memset(service->discovered, 0, sizeof(service->discovered));
    service->discovered_count = 0U;
    service->discovered_overflow = false;
    service->discovery_requested = false;
    service->state = TL_DS18B20_DISCOVERY_START;
}

static void tl_ds18b20_start_candidate(TlDs18b20Service *service,
                                        uint32_t now_ms) {
    if (service->search.last_device) {
        tl_ds18b20_finish_discovery(service, now_ms);
        return;
    }
    if (!service->bus.reset(service->bus.context)) {
        if (service->search.completed_candidates == 0U) {
            tl_ds18b20_finish_discovery(service, now_ms);
        } else {
            tl_ds18b20_abort_discovery(service, now_ms);
        }
        return;
    }
    tl_onewire_write_byte(&service->bus, TL_DS18B20_CMD_SEARCH_ROM);
    service->search.last_zero = 0U;
    service->search.bit_number = 1U;
    service->search.rom_byte_number = 0U;
    service->search.rom_byte_mask = 1U;
    service->state = TL_DS18B20_DISCOVERY_BITS;
}

static void tl_ds18b20_complete_candidate(TlDs18b20Service *service,
                                          uint32_t now_ms) {
    TlDs18b20Rom rom;
    memcpy(rom.bytes, service->search.rom, sizeof(rom.bytes));
    service->search.last_discrepancy = service->search.last_zero;
    service->search.last_device = service->search.last_zero == 0U;
    ++service->search.completed_candidates;

    if (!tl_ds18b20_rom_is_valid(&rom)) {
        ++service->diagnostics.rom_crc_errors;
    } else {
        tl_ds18b20_add_discovered(service, &rom);
    }
    service->state = service->search.last_device ? TL_DS18B20_IDLE :
                                                    TL_DS18B20_DISCOVERY_START;
    if (service->search.last_device) {
        tl_ds18b20_finish_discovery(service, now_ms);
    }
}

static void tl_ds18b20_process_search(TlDs18b20Service *service,
                                      uint32_t now_ms) {
    uint8_t processed = 0U;

    while (processed < service->config.search_bits_per_poll &&
           service->search.bit_number <= 64U) {
        bool id_bit = service->bus.read_bit(service->bus.context);
        bool complement_bit = service->bus.read_bit(service->bus.context);
        bool direction;

        if (id_bit && complement_bit) {
            tl_ds18b20_abort_discovery(service, now_ms);
            return;
        }
        if (id_bit != complement_bit) {
            direction = id_bit;
        } else {
            if (service->search.bit_number < service->search.last_discrepancy) {
                direction = (service->search.rom[service->search.rom_byte_number] &
                             service->search.rom_byte_mask) != 0U;
            } else {
                direction = service->search.bit_number == service->search.last_discrepancy;
            }
            if (!direction) {
                service->search.last_zero = service->search.bit_number;
            }
        }
        if (direction) {
            service->search.rom[service->search.rom_byte_number] |= service->search.rom_byte_mask;
        } else {
            service->search.rom[service->search.rom_byte_number] &=
                (uint8_t)~service->search.rom_byte_mask;
        }
        service->bus.write_bit(service->bus.context, direction);
        service->search.rom_byte_mask <<= 1U;
        if (service->search.rom_byte_mask == 0U) {
            ++service->search.rom_byte_number;
            service->search.rom_byte_mask = 1U;
        }
        ++service->search.bit_number;
        ++processed;
    }
    if (service->search.bit_number > 64U) {
        tl_ds18b20_complete_candidate(service, now_ms);
    }
}

static void tl_ds18b20_select(TlDs18b20Service *service,
                               const TlDs18b20Rom *rom) {
    tl_onewire_write_byte(&service->bus, TL_DS18B20_CMD_MATCH_ROM);
    for (uint8_t index = 0U; index < TL_DS18B20_ROM_SIZE; ++index) {
        tl_onewire_write_byte(&service->bus, rom->bytes[index]);
    }
}

static TlDs18b20Status tl_ds18b20_read_temperature(TlDs18b20Service *service,
                                                    TlDs18b20Device *device,
                                                    uint32_t now_ms) {
    uint8_t scratchpad[TL_DS18B20_SCRATCHPAD_SIZE];
    int16_t temperature_x100;

    if (!service->bus.reset(service->bus.context)) {
        return TL_DS18B20_STATUS_BUS_ERROR;
    }
    tl_ds18b20_select(service, &device->rom);
    tl_onewire_write_byte(&service->bus, TL_DS18B20_CMD_READ_SCRATCHPAD);
    for (uint8_t index = 0U; index < TL_DS18B20_SCRATCHPAD_SIZE; ++index) {
        scratchpad[index] = tl_onewire_read_byte(&service->bus);
    }
    if (tl_ds18b20_crc8(scratchpad, TL_DS18B20_SCRATCHPAD_SIZE - 1U) != scratchpad[8]) {
        ++service->diagnostics.scratchpad_crc_errors;
        return TL_DS18B20_STATUS_SCRATCHPAD_CRC_ERROR;
    }
    if (!tl_ds18b20_decode_temperature(scratchpad, &temperature_x100)) {
        ++service->diagnostics.out_of_range_errors;
        return TL_DS18B20_STATUS_OUT_OF_RANGE;
    }
    device->temperature_x100 = temperature_x100;
    /* All ROMs in a common SKIP ROM conversion receive the same timestamp:
       first foreground confirmation that Convert T was ready, not read time. */
    device->measurement_timestamp_ms = service->conversion_completed
                                           ? service->cycle_measurement_timestamp_ms
                                           : now_ms;
    device->measurement_valid = true;
    device->has_valid_measurement = true;
    tl_ds18b20_update_temperature_statistics(device, temperature_x100,
                                             device->measurement_timestamp_ms);
    return TL_DS18B20_STATUS_OK;
}

static uint8_t tl_ds18b20_next_present_slot(const TlDs18b20Service *service,
                                            uint8_t start) {
    while (start < TL_DS18B20_MAX_DEVICES && !service->devices[start].present) {
        ++start;
    }
    return start;
}

static void tl_ds18b20_start_conversion(TlDs18b20Service *service,
                                        uint32_t now_ms) {
    if (tl_ds18b20_present_count(service) == 0U) {
        service->next_sample_ms = now_ms + service->config.sample_period_ms;
        return;
    }
    if (!service->bus.reset(service->bus.context)) {
        tl_ds18b20_invalidate_present(service, TL_DS18B20_STATUS_BUS_ERROR);
        ++service->diagnostics.bus_errors;
        service->next_sample_ms = now_ms + service->config.sample_period_ms;
        service->next_discovery_ms = now_ms;
        return;
    }
    tl_onewire_write_byte(&service->bus, TL_DS18B20_CMD_SKIP_ROM);
    tl_onewire_write_byte(&service->bus, TL_DS18B20_CMD_CONVERT_T);
    service->conversion_started_ms = now_ms;
    service->conversion_ready_ms = now_ms + service->config.conversion_time_ms;
    service->cycle_had_error = false;
    service->conversion_completed = false;
    ++service->diagnostics.measurement_cycles_started;
    if (service->cycle_started != NULL) {
        service->cycle_started(service->cycle_started_context, now_ms);
    }
    service->state = TL_DS18B20_CONVERTING;
}

static void tl_ds18b20_finish_reading(TlDs18b20Service *service, uint32_t now_ms) {
    uint32_t duration_ms = now_ms - service->conversion_started_ms;

    ++service->diagnostics.measurement_cycles_completed;
    service->diagnostics.last_cycle_duration_ms = duration_ms;
    service->diagnostics.total_cycle_duration_ms += duration_ms;
    if (service->diagnostics.minimum_cycle_duration_ms == 0U ||
        duration_ms < service->diagnostics.minimum_cycle_duration_ms) {
        service->diagnostics.minimum_cycle_duration_ms = duration_ms;
    }
    if (duration_ms > service->diagnostics.maximum_cycle_duration_ms) {
        service->diagnostics.maximum_cycle_duration_ms = duration_ms;
    }
    if (duration_ms > service->config.sample_period_ms) {
        service->diagnostics.missed_periods +=
            (duration_ms - 1U) / service->config.sample_period_ms;
    }
    if (service->cycle_had_error) {
        ++service->diagnostics.measurement_cycles_failed;
    }
    if (service->cycle_finished != NULL) {
        service->cycle_finished(service->cycle_context, service->conversion_completed);
    }
    service->state = TL_DS18B20_IDLE;
    service->next_sample_ms = service->conversion_started_ms + service->config.sample_period_ms;
}

static void tl_ds18b20_process_reading(TlDs18b20Service *service,
                                       uint32_t now_ms) {
    TlDs18b20Device *device;
    TlDs18b20Status status;

    service->read_slot = tl_ds18b20_next_present_slot(service, service->read_slot);
    if (service->read_slot >= TL_DS18B20_MAX_DEVICES) {
        tl_ds18b20_finish_reading(service, now_ms);
        return;
    }
    device = &service->devices[service->read_slot];
    status = tl_ds18b20_read_temperature(service, device, now_ms);
    if (status == TL_DS18B20_STATUS_BUS_ERROR) {
        tl_ds18b20_invalidate_present(service, status);
        ++service->diagnostics.bus_errors;
        service->next_discovery_ms = now_ms;
        service->cycle_had_error = true;
        tl_ds18b20_finish_reading(service, now_ms);
        return;
    }
    device->measurement_valid = status == TL_DS18B20_STATUS_OK;
    device->status = status;
    if (status != TL_DS18B20_STATUS_OK) {
        service->cycle_had_error = true;
    }
    if (service->device_read != NULL) {
        service->device_read(service->cycle_context, &device->rom,
                             status == TL_DS18B20_STATUS_OK);
    }
    ++service->read_slot;
}

bool tl_ds18b20_init(TlDs18b20Service *service, const TlOneWireBus *bus,
                     const TlDs18b20Config *config, uint32_t now_ms) {
    TlDs18b20Config defaults;

    if (service == NULL || bus == NULL || bus->reset == NULL ||
        bus->write_bit == NULL || bus->read_bit == NULL) {
        return false;
    }
    defaults = tl_ds18b20_default_config();
    if (config != NULL) {
        defaults = *config;
    }
    if (defaults.sample_period_ms < defaults.conversion_time_ms ||
        defaults.conversion_timeout_ms < defaults.conversion_time_ms ||
        defaults.discovery_period_ms == 0U || defaults.discovery_retry_ms == 0U ||
        defaults.search_bits_per_poll == 0U) {
        return false;
    }
    memset(service, 0, sizeof(*service));
    service->bus = *bus;
    service->config = defaults;
    service->next_sample_ms = now_ms;
    service->next_discovery_ms = now_ms;
    service->discovery_requested = true;
    service->running = true;
    service->state = TL_DS18B20_IDLE;
    return true;
}

void tl_ds18b20_poll(TlDs18b20Service *service, uint32_t now_ms) {
    if (service == NULL || !service->running) {
        return;
    }
    if (service->persistence_paused) {
        return;
    }
    switch (service->state) {
    case TL_DS18B20_DISCOVERY_START:
        tl_ds18b20_start_candidate(service, now_ms);
        return;
    case TL_DS18B20_DISCOVERY_BITS:
        tl_ds18b20_process_search(service, now_ms);
        return;
    case TL_DS18B20_CONVERTING:
        if ((uint32_t)(now_ms - service->conversion_started_ms) >
            service->config.conversion_timeout_ms) {
            tl_ds18b20_invalidate_present(service, TL_DS18B20_STATUS_CONVERSION_TIMEOUT);
            ++service->diagnostics.conversion_timeouts;
            service->cycle_had_error = true;
            tl_ds18b20_finish_reading(service, now_ms);
        } else if (tl_ds18b20_time_reached(now_ms, service->conversion_ready_ms)) {
            service->cycle_measurement_timestamp_ms = now_ms;
            service->conversion_completed = true;
            if (service->conversion_complete != NULL) {
                service->conversion_complete(service->cycle_context, now_ms);
            }
            service->read_slot = 0U;
            service->state = TL_DS18B20_READING;
        }
        return;
    case TL_DS18B20_READING:
        tl_ds18b20_process_reading(service, now_ms);
        return;
    case TL_DS18B20_IDLE:
    default:
        break;
    }
    if (service->persistence_pause_requested) {
        service->persistence_pause_requested = false;
        service->persistence_paused = true;
        ++service->diagnostics.controlled_pause_count;
        return;
    }
    if (service->discovery_requested ||
        tl_ds18b20_time_reached(now_ms, service->next_discovery_ms)) {
        tl_ds18b20_start_discovery(service);
    } else if (tl_ds18b20_time_reached(now_ms, service->next_sample_ms)) {
        tl_ds18b20_start_conversion(service, now_ms);
    }
}

bool tl_ds18b20_is_idle(const TlDs18b20Service *service) {
    return service != NULL && service->running &&
           service->state == TL_DS18B20_IDLE && !service->persistence_paused;
}

bool tl_ds18b20_pause_for_persistence(TlDs18b20Service *service) {
    if (!tl_ds18b20_is_idle(service)) {
        return false;
    }
    service->persistence_paused = true;
    ++service->diagnostics.controlled_pause_count;
    return true;
}

void tl_ds18b20_request_persistence_pause(TlDs18b20Service *service) {
    if (service != NULL && service->running && !service->persistence_paused) {
        service->persistence_pause_requested = true;
    }
}

bool tl_ds18b20_is_persistence_paused(const TlDs18b20Service *service) {
    return service != NULL && service->running && service->persistence_paused;
}

void tl_ds18b20_resume_after_persistence(TlDs18b20Service *service,
                                         uint32_t now_ms) {
    if (service == NULL || !service->persistence_paused) {
        return;
    }
    service->persistence_paused = false;
    service->persistence_pause_requested = false;
    service->next_sample_ms = now_ms;
}

void tl_ds18b20_request_discovery(TlDs18b20Service *service) {
    if (service != NULL) {
        service->discovery_requested = true;
    }
}

void tl_ds18b20_reset_temperature_statistics(TlDs18b20Service *service) {
    if (service == NULL) {
        return;
    }
    for (uint8_t slot = 0U; slot < TL_DS18B20_MAX_DEVICES; ++slot) {
        if (service->devices[slot].registered) {
            memset(&service->devices[slot].temperature_statistics, 0,
                   sizeof(service->devices[slot].temperature_statistics));
        }
    }
}

void tl_ds18b20_set_cycle_started_callback(
    TlDs18b20Service *service, TlDs18b20CycleStartedCallback callback,
    void *context) {
    if (service != NULL) {
        service->cycle_started = callback;
        service->cycle_started_context = context;
    }
}

void tl_ds18b20_set_cycle_callbacks(TlDs18b20Service *service,
                                    TlDs18b20ConversionCompleteCallback conversion_complete,
                                    TlDs18b20DeviceReadCallback device_read,
                                    TlDs18b20CycleFinishedCallback cycle_finished,
                                    void *context) {
    if (service == NULL) return;
    service->conversion_complete = conversion_complete;
    service->device_read = device_read;
    service->cycle_finished = cycle_finished;
    service->cycle_context = context;
}

void tl_ds18b20_stop(TlDs18b20Service *service) {
    if (service != NULL) {
        service->running = false;
        service->state = TL_DS18B20_IDLE;
    }
}

uint8_t tl_ds18b20_present_count(const TlDs18b20Service *service) {
    uint8_t count = 0U;
    if (service == NULL) {
        return 0U;
    }
    for (uint8_t slot = 0U; slot < TL_DS18B20_MAX_DEVICES; ++slot) {
        if (service->devices[slot].present) {
            ++count;
        }
    }
    return count;
}

bool tl_ds18b20_get_device(const TlDs18b20Service *service, uint8_t slot,
                           TlDs18b20Device *device) {
    if (service == NULL || device == NULL || slot >= TL_DS18B20_MAX_DEVICES ||
        !service->devices[slot].registered) {
        return false;
    }
    *device = service->devices[slot];
    return true;
}

bool tl_ds18b20_find_device(const TlDs18b20Service *service,
                            const TlDs18b20Rom *rom, TlDs18b20Device *device) {
    int8_t slot;
    if (service == NULL || rom == NULL || device == NULL) {
        return false;
    }
    slot = tl_ds18b20_find_slot(service, rom);
    if (slot < 0) {
        return false;
    }
    *device = service->devices[(uint8_t)slot];
    return true;
}

void tl_ds18b20_get_diagnostics(const TlDs18b20Service *service,
                                TlDs18b20Diagnostics *diagnostics) {
    if (service == NULL || diagnostics == NULL) {
        return;
    }
    *diagnostics = service->diagnostics;
    diagnostics->discovery_in_progress =
        service->state == TL_DS18B20_DISCOVERY_START ||
        service->state == TL_DS18B20_DISCOVERY_BITS;
}
