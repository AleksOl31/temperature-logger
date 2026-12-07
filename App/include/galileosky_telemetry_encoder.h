#ifndef TL_GALILEOSKY_TELEMETRY_ENCODER_H
#define TL_GALILEOSKY_TELEMETRY_ENCODER_H

#include "measurement_cycle.h"
#include "telemetry_snapshot.h"

#include <stddef.h>
#include <stdint.h>

enum {
    TL_GALILEOSKY_TELEMETRY_IMEI_DIGITS = 15U,
    TL_GALILEOSKY_TELEMETRY_IMEI_BUFFER_SIZE = 16U,
    /* IMEI, UTC tag 0x20, ten 6-byte extended values and framing. */
    TL_GALILEOSKY_TELEMETRY_MAX_PACKET_SIZE = 89U
};

typedef enum {
    TL_GALILEOSKY_TELEMETRY_OK = 0,
    TL_GALILEOSKY_TELEMETRY_INVALID_ARGUMENT,
    TL_GALILEOSKY_TELEMETRY_INVALID_IMEI,
    TL_GALILEOSKY_TELEMETRY_UNTRUSTED_TIME,
    TL_GALILEOSKY_TELEMETRY_INVALID_CYCLE,
    TL_GALILEOSKY_TELEMETRY_NO_MEASUREMENTS,
    TL_GALILEOSKY_TELEMETRY_INSUFFICIENT_BUFFER,
    TL_GALILEOSKY_TELEMETRY_ENCODING_ERROR
} TlGalileoskyTelemetryEncodeStatus;

/* Immutable caller-owned inputs.  The builder does not read RTC, HAL ticks,
 * UART or global application state: the timestamp is the timestamp captured
 * at common Convert T completion for this exact measurement cycle. */
typedef struct {
    const TlTelemetrySnapshot *snapshot;
    const TlMeasurementCycleMetadata *measurement;
    const char *imei;
} TlGalileoskyTelemetryInput;

/* CRC16 with initial value 0xFFFF and polynomial 0xA001, matching the
   Galileosky server framing. */
uint16_t tl_galileosky_telemetry_crc16(const uint8_t *data, size_t length);

/* Builds one timestamped Galileosky data packet.  The IMEI must be a
 * NUL-terminated, 15-digit, Luhn-valid string.  A packet is refused unless
 * measurement is a ready, trusted cycle with a valid anchor generation and
 * each emitted channel belongs to that cycle timestamp.  On failure where
 * out_size is non-NULL, *out_size is zero and output remains untouched.
 * No UART, HAL, Flash, heap or global transport state is accessed. */
TlGalileoskyTelemetryEncodeStatus tl_galileosky_telemetry_build(
    const TlGalileoskyTelemetryInput *input,
    uint8_t *output,
    size_t output_capacity,
    size_t *out_size);

#endif /* TL_GALILEOSKY_TELEMETRY_ENCODER_H */
