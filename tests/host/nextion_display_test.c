#include "nextion_display.h"

#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { printf("%d: %s\n", __LINE__, #x); return false; } } while (0)

static void put_device(TlDs18b20Service *service, uint8_t slot, uint8_t id,
                       int16_t temperature, bool present, bool valid, uint32_t stamp) {
    TlDs18b20Device *device = &service->devices[slot];
    device->registered = true;
    device->rom.bytes[0] = 0x28U;
    device->rom.bytes[1] = id;
    device->rom.bytes[7] = tl_ds18b20_crc8(device->rom.bytes, 7U);
    device->present = present;
    device->measurement_valid = valid;
    device->has_valid_measurement = valid;
    device->temperature_x100 = temperature;
    device->measurement_timestamp_ms = stamp;
}

static bool test_sorted_slots_and_states(void) {
    TlDs18b20Service service = {0};
    TlNextionDisplaySlot slots[TL_NEXTION_DISPLAY_SLOTS];
    put_device(&service, 0U, 8U, 2345, true, true, 1000U);
    put_device(&service, 1U, 2U, -55, true, true, 1000U);
    put_device(&service, 2U, 4U, 0, false, false, 0U);
    put_device(&service, 3U, 6U, 0, true, false, 0U);
    tl_nextion_build_display_slots(&service, 2000U, slots);
    CHECK(slots[0].rom.bytes[1] == 2U && strcmp(slots[0].text, "-0.6") == 0);
    CHECK(slots[1].rom.bytes[1] == 4U && strcmp(slots[1].text, "ABSENT") == 0);
    CHECK(slots[2].rom.bytes[1] == 6U && strcmp(slots[2].text, "ERR") == 0);
    CHECK(slots[3].rom.bytes[1] == 8U && strcmp(slots[3].text, "23.5") == 0);
    CHECK(slots[4].state == TL_NEXTION_SLOT_EMPTY && strcmp(slots[4].text, "--.-") == 0);
    return true;
}

static bool test_stale_and_wrap(void) {
    TlDs18b20Service service = {0};
    TlNextionDisplaySlot slots[TL_NEXTION_DISPLAY_SLOTS];
    put_device(&service, 0U, 1U, 100, true, true, UINT32_MAX - 10U);
    tl_nextion_build_display_slots(&service, 3000U, slots);
    CHECK(slots[0].state == TL_NEXTION_SLOT_STALE && strcmp(slots[0].text, "STALE") == 0);
    put_device(&service, 0U, 1U, 100, true, true, UINT32_MAX - 1000U);
    tl_nextion_build_display_slots(&service, 500U, slots);
    CHECK(slots[0].state == TL_NEXTION_SLOT_OK);
    return true;
}

static bool test_previous_measurement_survives_rediscovery(void) {
    TlDs18b20Service service = {0};
    TlNextionDisplaySlot slots[TL_NEXTION_DISPLAY_SLOTS];

    put_device(&service, 0U, 1U, 2312, true, true, 1000U);
    /* Matches tl_ds18b20_apply_discovery(): ROM is again present, but the
       next Convert T has not completed and the previous sample is fresh. */
    service.devices[0].measurement_valid = false;
    service.devices[0].status = TL_DS18B20_STATUS_NONE;
    tl_nextion_build_display_slots(&service, 2000U, slots);
    CHECK(slots[0].state == TL_NEXTION_SLOT_OK && strcmp(slots[0].text, "23.1") == 0);
    tl_nextion_build_display_slots(&service, 5001U, slots);
    CHECK(slots[0].state == TL_NEXTION_SLOT_STALE && strcmp(slots[0].text, "STALE") == 0);
    service.devices[0].has_valid_measurement = false;
    tl_nextion_build_display_slots(&service, 2000U, slots);
    CHECK(slots[0].state == TL_NEXTION_SLOT_ERROR && strcmp(slots[0].text, "ERR") == 0);
    return true;
}

static bool test_ten_devices_in_rom_order(void) {
    TlDs18b20Service service = {0};
    TlNextionDisplaySlot slots[TL_NEXTION_DISPLAY_SLOTS];
    static const uint8_t unsorted[TL_NEXTION_DISPLAY_SLOTS] =
        {9U, 1U, 7U, 3U, 8U, 2U, 10U, 5U, 4U, 6U};
    for (uint8_t index = 0U; index < TL_NEXTION_DISPLAY_SLOTS; ++index) {
        put_device(&service, index, unsorted[index], (int16_t)(1000 + index), true, true,
                   100U);
    }
    tl_nextion_build_display_slots(&service, 200U, slots);
    for (uint8_t index = 0U; index < TL_NEXTION_DISPLAY_SLOTS; ++index) {
        CHECK(slots[index].rom.bytes[1] == index + 1U);
        CHECK(slots[index].state == TL_NEXTION_SLOT_OK);
    }
    return true;
}

static bool test_logical_channels_follow_rom_not_discovery_order(void) {
    TlDs18b20Service service = {0};
    TlChannelModel model;
    TlNextionDisplaySlot slots[TL_NEXTION_DISPLAY_SLOTS];

    /* Discovery deliberately lists ROM 8 before ROM 2. */
    put_device(&service, 0U, 8U, 2812, true, true, 1000U);
    put_device(&service, 1U, 2U, 1734, true, true, 1000U);
    tl_channel_model_init(&model);
    tl_channel_begin_draft(&model);
    CHECK(tl_channel_draft_assign(&model, 0U, &service.devices[1].rom, false) == TL_CHANNEL_RESULT_OK);
    CHECK(tl_channel_draft_assign(&model, 1U, &service.devices[0].rom, false) == TL_CHANNEL_RESULT_OK);
    CHECK(tl_channel_apply_draft(&model) == TL_CHANNEL_RESULT_OK);
    tl_channel_refresh_measurements(&model, &service, 1500U);
    tl_nextion_build_channel_slots(&model, slots);
    CHECK(slots[0].rom.bytes[1] == 2U && strcmp(slots[0].text, "17.3") == 0);
    CHECK(slots[1].rom.bytes[1] == 8U && strcmp(slots[1].text, "28.1") == 0);

    /* Reversing physical slots cannot exchange logical values. */
    {
        TlDs18b20Device swapped = service.devices[0];
        service.devices[0] = service.devices[1];
        service.devices[1] = swapped;
    }
    tl_channel_refresh_measurements(&model, &service, 1600U);
    tl_nextion_build_channel_slots(&model, slots);
    CHECK(strcmp(slots[0].text, "17.3") == 0);
    CHECK(strcmp(slots[1].text, "28.1") == 0);
    return true;
}

int main(void) {
    if (!test_sorted_slots_and_states() || !test_stale_and_wrap() ||
        !test_previous_measurement_survives_rediscovery() ||
        !test_ten_devices_in_rom_order() ||
        !test_logical_channels_follow_rom_not_discovery_order()) return 1;
    puts("PASS nextion display");
    return 0;
}
