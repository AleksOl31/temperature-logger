#ifndef TL_DS18B20_H
#define TL_DS18B20_H

#include "onewire_bus.h"

#include <stdbool.h>
#include <stdint.h>

enum {
    TL_DS18B20_ROM_SIZE = 8U,
    TL_DS18B20_SCRATCHPAD_SIZE = 9U,
    TL_DS18B20_MAX_DEVICES = 10U,
    TL_DS18B20_DEFAULT_SAMPLE_PERIOD_MS = 1000U,
    TL_DS18B20_DEFAULT_CONVERSION_TIME_MS = 750U,
    TL_DS18B20_DEFAULT_CONVERSION_TIMEOUT_MS = 800U,
    TL_DS18B20_DEFAULT_DISCOVERY_PERIOD_MS = 5000U
};

typedef struct {
    uint8_t bytes[TL_DS18B20_ROM_SIZE];
} TlDs18b20Rom;

typedef enum {
    TL_DS18B20_STATUS_NONE = 0,
    TL_DS18B20_STATUS_OK,
    TL_DS18B20_STATUS_NOT_PRESENT,
    TL_DS18B20_STATUS_BUS_ERROR,
    TL_DS18B20_STATUS_ROM_CRC_ERROR,
    TL_DS18B20_STATUS_SCRATCHPAD_CRC_ERROR,
    TL_DS18B20_STATUS_OUT_OF_RANGE,
    TL_DS18B20_STATUS_CONVERSION_TIMEOUT,
    TL_DS18B20_STATUS_DEVICE_LIMIT
} TlDs18b20Status;

typedef struct {
    int16_t minimum_temperature_x100;
    int16_t maximum_temperature_x100;
    uint32_t minimum_timestamp_ms;
    uint32_t maximum_timestamp_ms;
    bool valid;
} TlDs18b20TemperatureStatistics;

typedef struct {
    TlDs18b20Rom rom;
    int16_t temperature_x100;
    uint32_t measurement_timestamp_ms;
    TlDs18b20TemperatureStatistics temperature_statistics;
    bool registered;
    bool present;
    bool measurement_valid;
    bool has_valid_measurement;
    TlDs18b20Status status;
} TlDs18b20Device;

typedef struct {
    uint32_t sample_period_ms;
    uint32_t conversion_time_ms;
    uint32_t conversion_timeout_ms;
    uint32_t discovery_period_ms;
    uint32_t discovery_retry_ms;
    uint8_t search_bits_per_poll;
} TlDs18b20Config;

typedef struct {
    uint32_t completed_discovery_cycles;
    uint32_t bus_errors;
    uint32_t rom_crc_errors;
    uint32_t scratchpad_crc_errors;
    uint32_t out_of_range_errors;
    uint32_t conversion_timeouts;
    uint32_t overflow_events;
    uint32_t measurement_cycles_started;
    uint32_t measurement_cycles_completed;
    uint32_t measurement_cycles_failed;
    uint32_t missed_periods;
    uint32_t last_cycle_duration_ms;
    uint32_t minimum_cycle_duration_ms;
    uint32_t maximum_cycle_duration_ms;
    uint64_t total_cycle_duration_ms;
    uint32_t controlled_pause_count;
    bool discovery_in_progress;
    bool device_limit_exceeded;
} TlDs18b20Diagnostics;

typedef void (*TlDs18b20CycleStartedCallback)(void *context, uint32_t now_ms);
typedef void (*TlDs18b20ConversionCompleteCallback)(void *context, uint32_t now_ms);
typedef void (*TlDs18b20DeviceReadCallback)(void *context,
                                             const TlDs18b20Rom *rom,
                                             bool success);
typedef void (*TlDs18b20CycleFinishedCallback)(void *context,
                                                bool conversion_completed);

typedef enum {
    TL_DS18B20_IDLE,
    TL_DS18B20_DISCOVERY_START,
    TL_DS18B20_DISCOVERY_BITS,
    TL_DS18B20_CONVERTING,
    TL_DS18B20_READING
} TlDs18b20State;

typedef struct {
    uint8_t rom[TL_DS18B20_ROM_SIZE];
    uint8_t last_discrepancy;
    uint8_t last_zero;
    uint8_t bit_number;
    uint8_t rom_byte_number;
    uint8_t rom_byte_mask;
    uint8_t completed_candidates;
    bool last_device;
} TlDs18b20Search;

typedef struct {
    TlOneWireBus bus;
    TlDs18b20Config config;
    TlDs18b20Device devices[TL_DS18B20_MAX_DEVICES];
    TlDs18b20Rom discovered[TL_DS18B20_MAX_DEVICES];
    TlDs18b20Search search;
    TlDs18b20Diagnostics diagnostics;
    uint32_t next_sample_ms;
    uint32_t next_discovery_ms;
    uint32_t conversion_started_ms;
    uint32_t conversion_ready_ms;
    uint32_t cycle_measurement_timestamp_ms;
    uint8_t discovered_count;
    uint8_t read_slot;
    bool discovery_requested;
    bool discovered_overflow;
    bool running;
    bool cycle_had_error;
    bool conversion_completed;
    bool persistence_paused;
    bool persistence_pause_requested;
    TlDs18b20CycleStartedCallback cycle_started;
    void *cycle_started_context;
    TlDs18b20ConversionCompleteCallback conversion_complete;
    TlDs18b20DeviceReadCallback device_read;
    TlDs18b20CycleFinishedCallback cycle_finished;
    void *cycle_context;
    TlDs18b20State state;
} TlDs18b20Service;

TlDs18b20Config tl_ds18b20_default_config(void);
uint8_t tl_ds18b20_crc8(const uint8_t *data, uint8_t length);
bool tl_ds18b20_rom_is_valid(const TlDs18b20Rom *rom);
bool tl_ds18b20_decode_temperature(const uint8_t scratchpad[TL_DS18B20_SCRATCHPAD_SIZE],
                                   int16_t *temperature_x100);

bool tl_ds18b20_init(TlDs18b20Service *service, const TlOneWireBus *bus,
                     const TlDs18b20Config *config, uint32_t now_ms);
void tl_ds18b20_poll(TlDs18b20Service *service, uint32_t now_ms);
bool tl_ds18b20_pause_for_persistence(TlDs18b20Service *service);
void tl_ds18b20_request_persistence_pause(TlDs18b20Service *service);
bool tl_ds18b20_is_persistence_paused(const TlDs18b20Service *service);
void tl_ds18b20_resume_after_persistence(TlDs18b20Service *service,
                                         uint32_t now_ms);
bool tl_ds18b20_is_idle(const TlDs18b20Service *service);
void tl_ds18b20_request_discovery(TlDs18b20Service *service);
void tl_ds18b20_reset_temperature_statistics(TlDs18b20Service *service);
void tl_ds18b20_set_cycle_started_callback(
    TlDs18b20Service *service, TlDs18b20CycleStartedCallback callback,
    void *context);
void tl_ds18b20_set_cycle_callbacks(TlDs18b20Service *service,
                                    TlDs18b20ConversionCompleteCallback conversion_complete,
                                    TlDs18b20DeviceReadCallback device_read,
                                    TlDs18b20CycleFinishedCallback cycle_finished,
                                    void *context);
void tl_ds18b20_stop(TlDs18b20Service *service);
uint8_t tl_ds18b20_present_count(const TlDs18b20Service *service);
bool tl_ds18b20_get_device(const TlDs18b20Service *service, uint8_t slot,
                           TlDs18b20Device *device);
bool tl_ds18b20_find_device(const TlDs18b20Service *service,
                            const TlDs18b20Rom *rom, TlDs18b20Device *device);
void tl_ds18b20_get_diagnostics(const TlDs18b20Service *service,
                                TlDs18b20Diagnostics *diagnostics);

#endif /* TL_DS18B20_H */
