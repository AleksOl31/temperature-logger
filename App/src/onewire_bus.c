#include "onewire_bus.h"

void tl_onewire_write_byte(const TlOneWireBus *bus, uint8_t value) {
    for (uint8_t bit = 0U; bit < 8U; ++bit) {
        bus->write_bit(bus->context, (value & (uint8_t)(1U << bit)) != 0U);
    }
}

uint8_t tl_onewire_read_byte(const TlOneWireBus *bus) {
    uint8_t value = 0U;

    for (uint8_t bit = 0U; bit < 8U; ++bit) {
        if (bus->read_bit(bus->context)) {
            value |= (uint8_t)(1U << bit);
        }
    }
    return value;
}
