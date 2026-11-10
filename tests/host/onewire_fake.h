#ifndef TL_ONEWIRE_FAKE_H
#define TL_ONEWIRE_FAKE_H

#include "ds18b20.h"

#include <stdbool.h>
#include <stdint.h>

void tl_onewire_fake_reset(void);
TlOneWireBus tl_onewire_fake_bus(void);
bool tl_onewire_fake_add(const TlDs18b20Rom *rom, int16_t raw_temperature);
bool tl_onewire_fake_set_temperature(const TlDs18b20Rom *rom,
                                     int16_t raw_temperature);
bool tl_onewire_fake_set_connected(const TlDs18b20Rom *rom, bool connected);
bool tl_onewire_fake_set_scratchpad_crc(const TlDs18b20Rom *rom, bool valid);
void tl_onewire_fake_force_reset_failure(bool enabled);
uint32_t tl_onewire_fake_convert_count(void);

#endif /* TL_ONEWIRE_FAKE_H */
