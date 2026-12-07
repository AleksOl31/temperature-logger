#include "galileosky_telemetry_encoder.h"

#include "device_identity.h"
#include "rtc_trust_core.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

enum {
    TL_GALILEOSKY_PACKET_HEADER = 0x01U,
    TL_GALILEOSKY_TAG_IMEI = 0x03U,
    TL_GALILEOSKY_TAG_TIMESTAMP = 0x20U,
    TL_GALILEOSKY_TAG_EXTENDED = 0xFEU,
    TL_GALILEOSKY_FRAME_PREFIX_SIZE = 3U,
    TL_GALILEOSKY_FRAME_CRC_SIZE = 2U,
    TL_GALILEOSKY_EXTENDED_TAG_SIZE = 6U,
    TL_GALILEOSKY_IMEI_TAG_SIZE = 1U + TL_GALILEOSKY_TELEMETRY_IMEI_DIGITS,
    TL_GALILEOSKY_TIMESTAMP_TAG_SIZE = 1U + 4U,
    TL_GALILEOSKY_EXTENDED_HEADER_SIZE = 3U
};

static void write_u16_le(uint8_t *output, uint16_t value) {
    output[0] = (uint8_t)(value & 0xFFU);
    output[1] = (uint8_t)((value >> 8U) & 0xFFU);
}

static void write_u32_le(uint8_t *output, uint32_t value) {
    output[0] = (uint8_t)(value & 0xFFU);
    output[1] = (uint8_t)((value >> 8U) & 0xFFU);
    output[2] = (uint8_t)((value >> 16U) & 0xFFU);
    output[3] = (uint8_t)((value >> 24U) & 0xFFU);
}

static bool channel_is_publishable(const TlTelemetryChannel *channel,
                                   const TlMeasurementCycleMetadata *measurement) {
    return channel != NULL && channel->enabled && channel->bound &&
           channel->valid && channel->fresh &&
           channel->measurement_timestamp_ms == measurement->cycle_reference_ms;
}

static bool measurement_is_trusted(const TlMeasurementCycleMetadata *measurement) {
    return measurement != NULL && measurement->ready && measurement->cycle_id != 0U &&
           measurement->utc_valid && measurement->utc_trusted &&
           measurement->trust_state == TL_RTC_TRUST_TRUSTED &&
           measurement->utc_anchor_generation != 0U &&
           measurement->utc_seconds >= TL_RTC_TRUST_UNIX_MIN &&
           measurement->utc_seconds <= TL_RTC_TRUST_UNIX_MAX;
}

uint16_t tl_galileosky_telemetry_crc16(const uint8_t *data, size_t length) {
    uint16_t crc = 0xFFFFU;
    size_t index;

    if (data == NULL && length != 0U) return 0U;
    for (index = 0U; index < length; ++index) {
        uint8_t bit;
        crc ^= data[index];
        for (bit = 0U; bit < 8U; ++bit) {
            crc = (crc & 1U) != 0U ? (uint16_t)((crc >> 1U) ^ 0xA001U) :
                                      (uint16_t)(crc >> 1U);
        }
    }
    return crc;
}

TlGalileoskyTelemetryEncodeStatus tl_galileosky_telemetry_build(
    const TlGalileoskyTelemetryInput *input,
    uint8_t *output,
    size_t output_capacity,
    size_t *out_size) {
    uint8_t publishable_count = 0U;
    size_t extended_length;
    size_t payload_length;
    size_t total_length;
    size_t write_index;
    uint8_t channel_index;
    uint16_t crc;
    uint8_t encoded[TL_GALILEOSKY_TELEMETRY_MAX_PACKET_SIZE];

    if (out_size != NULL) *out_size = 0U;
    const TlTelemetrySnapshot *snapshot;
    const TlMeasurementCycleMetadata *measurement;
    const char *imei;

    if (input == NULL || output == NULL || out_size == NULL) {
        return TL_GALILEOSKY_TELEMETRY_INVALID_ARGUMENT;
    }
    snapshot = input->snapshot;
    measurement = input->measurement;
    imei = input->imei;
    if (snapshot == NULL || imei == NULL) return TL_GALILEOSKY_TELEMETRY_INVALID_ARGUMENT;
    if (snapshot->format_version != TL_TELEMETRY_SNAPSHOT_VERSION ||
        snapshot->channel_count != TL_LOGICAL_CHANNEL_COUNT) {
        return TL_GALILEOSKY_TELEMETRY_ENCODING_ERROR;
    }
    if (!tl_device_identity_is_valid_galileosky_id(imei)) {
        return TL_GALILEOSKY_TELEMETRY_INVALID_IMEI;
    }
    if (measurement == NULL || !measurement->ready ||
        !measurement->utc_valid || !measurement->utc_trusted ||
        measurement->trust_state != TL_RTC_TRUST_TRUSTED) {
        return TL_GALILEOSKY_TELEMETRY_UNTRUSTED_TIME;
    }
    if (!measurement_is_trusted(measurement)) {
        return TL_GALILEOSKY_TELEMETRY_INVALID_CYCLE;
    }

    for (channel_index = 0U; channel_index < TL_LOGICAL_CHANNEL_COUNT;
         ++channel_index) {
        const TlTelemetryChannel *channel = &snapshot->channels[channel_index];
        if (channel->logical_index != channel_index) {
            return TL_GALILEOSKY_TELEMETRY_ENCODING_ERROR;
        }
        if (channel_is_publishable(channel, measurement)) ++publishable_count;
    }
    if (publishable_count == 0U) {
        return TL_GALILEOSKY_TELEMETRY_NO_MEASUREMENTS;
    }

    extended_length = (size_t)publishable_count * TL_GALILEOSKY_EXTENDED_TAG_SIZE;
    payload_length = TL_GALILEOSKY_IMEI_TAG_SIZE + TL_GALILEOSKY_TIMESTAMP_TAG_SIZE +
                     TL_GALILEOSKY_EXTENDED_HEADER_SIZE + extended_length;
    total_length = TL_GALILEOSKY_FRAME_PREFIX_SIZE + payload_length +
                   TL_GALILEOSKY_FRAME_CRC_SIZE;
    if (payload_length > 0x7FFFU || total_length > TL_GALILEOSKY_TELEMETRY_MAX_PACKET_SIZE ||
        output_capacity < total_length) {
        return TL_GALILEOSKY_TELEMETRY_INSUFFICIENT_BUFFER;
    }

    encoded[0] = TL_GALILEOSKY_PACKET_HEADER;
    write_u16_le(&encoded[1], (uint16_t)payload_length);
    write_index = TL_GALILEOSKY_FRAME_PREFIX_SIZE;

    encoded[write_index++] = TL_GALILEOSKY_TAG_IMEI;
    for (channel_index = 0U;
         channel_index < TL_GALILEOSKY_TELEMETRY_IMEI_DIGITS;
         ++channel_index) {
        encoded[write_index++] = (uint8_t)imei[channel_index];
    }
    encoded[write_index++] = TL_GALILEOSKY_TAG_TIMESTAMP;
    write_u32_le(&encoded[write_index], measurement->utc_seconds);
    write_index += 4U;
    encoded[write_index++] = TL_GALILEOSKY_TAG_EXTENDED;
    write_u16_le(&encoded[write_index], (uint16_t)extended_length);
    write_index += 2U;

    for (channel_index = 0U; channel_index < TL_LOGICAL_CHANNEL_COUNT;
         ++channel_index) {
        const TlTelemetryChannel *channel = &snapshot->channels[channel_index];
        if (!channel_is_publishable(channel, measurement)) continue;
        write_u16_le(&encoded[write_index], (uint16_t)channel_index + 1U);
        write_index += 2U;
        write_u32_le(&encoded[write_index],
                     (uint32_t)(int32_t)channel->temperature_x100);
        write_index += 4U;
    }

    if (write_index + TL_GALILEOSKY_FRAME_CRC_SIZE != total_length) {
        return TL_GALILEOSKY_TELEMETRY_ENCODING_ERROR;
    }
    crc = tl_galileosky_telemetry_crc16(encoded, write_index);
    write_u16_le(&encoded[write_index], crc);
    memcpy(output, encoded, total_length);
    *out_size = total_length;
    return TL_GALILEOSKY_TELEMETRY_OK;
}
