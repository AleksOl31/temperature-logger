#ifndef TL_ONEWIRE_BUS_H
#define TL_ONEWIRE_BUS_H

#include <stdbool.h>
#include <stdint.h>

/*
 * Synchronous 1-Wire primitives.  A primitive occupies one protocol slot;
 * scheduling of discovery and temperature conversion belongs to ds18b20.c.
 */
typedef struct {
    void *context;
    bool (*reset)(void *context);
    void (*write_bit)(void *context, bool bit);
    bool (*read_bit)(void *context);
} TlOneWireBus;

void tl_onewire_write_byte(const TlOneWireBus *bus, uint8_t value);
uint8_t tl_onewire_read_byte(const TlOneWireBus *bus);

#endif /* TL_ONEWIRE_BUS_H */
