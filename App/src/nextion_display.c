#include "nextion_display.h"

#include <stdio.h>
#include <string.h>

static int tl_nextion_compare_rom(const TlDs18b20Rom *left, const TlDs18b20Rom *right) {
    return memcmp(left->bytes, right->bytes, TL_DS18B20_ROM_SIZE);
}

static bool tl_nextion_is_stale(uint32_t now_ms, uint32_t measured_ms) {
    return (uint32_t)(now_ms - measured_ms) > TL_NEXTION_STALE_MS;
}

static void tl_nextion_format_temperature(char text[8], int16_t temperature_x100) {
    int32_t tenths = temperature_x100;
    bool negative = tenths < 0;

    tenths = negative ? -tenths : tenths;
    tenths = (tenths + 5) / 10;
    (void)snprintf(text, 8U, "%s%ld.%ld", negative ? "-" : "", (long)(tenths / 10),
                   (long)(tenths % 10));
}

static void tl_nextion_build_slot(TlNextionDisplaySlot *slot,
                                  const TlDs18b20Device *device, uint32_t now_ms) {
    slot->rom = device->rom;
    if (!device->present) {
        slot->state = TL_NEXTION_SLOT_ABSENT;
        (void)strcpy(slot->text, "ABSENT");
    /* Discovery deliberately clears measurement_valid before the next Convert T.
       Keep the last verified sample visible until it is stale; otherwise every
       periodic Search ROM would turn all present sensors into a brief ERR. */
    } else if (device->has_valid_measurement &&
               !tl_nextion_is_stale(now_ms, device->measurement_timestamp_ms)) {
        if (device->temperature_x100 < -5500 || device->temperature_x100 > 12500) {
            slot->state = TL_NEXTION_SLOT_RANGE;
            (void)strcpy(slot->text, "RANGE");
        } else {
            slot->state = TL_NEXTION_SLOT_OK;
            tl_nextion_format_temperature(slot->text, device->temperature_x100);
        }
    } else if (device->has_valid_measurement) {
        slot->state = TL_NEXTION_SLOT_STALE;
        (void)strcpy(slot->text, "STALE");
    } else {
        slot->state = TL_NEXTION_SLOT_ERROR;
        (void)strcpy(slot->text, "ERR");
    }
}

void tl_nextion_build_display_slots(const TlDs18b20Service *service, uint32_t now_ms,
                                    TlNextionDisplaySlot slots[TL_NEXTION_DISPLAY_SLOTS]) {
    TlDs18b20Device devices[TL_NEXTION_DISPLAY_SLOTS];
    uint8_t count = 0U;

    for (uint8_t index = 0U; index < TL_NEXTION_DISPLAY_SLOTS; ++index) {
        (void)strcpy(slots[index].text, "--.-");
        slots[index].state = TL_NEXTION_SLOT_EMPTY;
        memset(&slots[index].rom, 0, sizeof(slots[index].rom));
    }
    if (service == NULL) {
        return;
    }
    for (uint8_t index = 0U; index < TL_DS18B20_MAX_DEVICES; ++index) {
        if (service->devices[index].registered && count < TL_NEXTION_DISPLAY_SLOTS) {
            devices[count++] = service->devices[index];
        }
    }
    for (uint8_t left = 1U; left < count; ++left) {
        TlDs18b20Device current = devices[left];
        uint8_t position = left;
        while (position > 0U &&
               tl_nextion_compare_rom(&current.rom, &devices[position - 1U].rom) < 0) {
            devices[position] = devices[position - 1U];
            --position;
        }
        devices[position] = current;
    }
    for (uint8_t index = 0U; index < count; ++index) {
        tl_nextion_build_slot(&slots[index], &devices[index], now_ms);
    }
}
