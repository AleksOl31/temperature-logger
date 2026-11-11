#include "channel_snapshot.h"
#include <string.h>
static bool equal(const TlDs18b20Rom *a,const TlDs18b20Rom *b){return memcmp(a->bytes,b->bytes,TL_DS18B20_ROM_SIZE)==0;}
static int compare_rom(const TlDs18b20Rom *a, const TlDs18b20Rom *b) {
    return memcmp(a->bytes, b->bytes, TL_DS18B20_ROM_SIZE);
}

void tl_channel_snapshot_capture(TlChannelSnapshot *s, const TlChannelModel *m,
                                 const TlDs18b20Service *v, uint32_t g,
                                 uint32_t now_ms) {
    if (s == NULL || m == NULL) return;
    memset(s, 0, sizeof(*s));
    s->generation = g;
    for (uint8_t c = 0U; c < TL_LOGICAL_CHANNEL_COUNT; ++c) {
        s->channels[c].configuration = m->committed[c];
        s->channels[c].measurement = m->measurement[c];
        /* measurement_valid is deliberately cleared between Search ROM and a
           new scratchpad read.  A snapshot must retain the last CRC-verified
           value while it is still within the freshness window. */
        if (!s->channels[c].configuration.enabled) {
            s->channels[c].measurement.status = TL_CHANNEL_DISABLED;
        } else if (!s->channels[c].configuration.assigned) {
            s->channels[c].measurement.status = TL_CHANNEL_UNASSIGNED;
        } else if (!s->channels[c].measurement.present) {
            s->channels[c].measurement.status = TL_CHANNEL_ABSENT;
        } else if (s->channels[c].measurement.has_valid_measurement &&
                   s->channels[c].measurement.fresh) {
            s->channels[c].measurement.status = TL_CHANNEL_OK;
        } else if (s->channels[c].measurement.has_valid_measurement) {
            s->channels[c].measurement.status = TL_CHANNEL_STALE;
        } else {
            s->channels[c].measurement.status = TL_CHANNEL_INVALID;
        }
    }
    if (v == NULL) return;
    for (uint8_t i = 0U; i < TL_DS18B20_MAX_DEVICES &&
                        s->sensor_count < TL_DS18B20_MAX_DEVICES; ++i) {
        const TlDs18b20Device *d = &v->devices[i];
        TlPhysicalSensorSnapshot *r;
        if (!d->registered) continue;
        r = &s->sensors[s->sensor_count++];
        r->rom = d->rom;
        r->present = d->present;
        r->fresh = d->has_valid_measurement &&
                   (uint32_t)(now_ms - d->measurement_timestamp_ms) <= TL_CHANNEL_FRESHNESS_MS;
        r->temperature_x100 = d->temperature_x100;
        r->channel = 0xFFU;
        for (uint8_t c = 0U; c < TL_LOGICAL_CHANNEL_COUNT; ++c) {
            if (m->committed[c].assigned && equal(&m->committed[c].rom, &d->rom)) {
                r->assigned = true;
                r->channel = c;
                break;
            }
        }
    }
    for (uint8_t i = 1U; i < s->sensor_count; ++i) {
        TlPhysicalSensorSnapshot value = s->sensors[i];
        uint8_t position = i;
        while (position > 0U && compare_rom(&value.rom, &s->sensors[position - 1U].rom) < 0) {
            s->sensors[position] = s->sensors[position - 1U];
            --position;
        }
        s->sensors[position] = value;
    }
}
