#include "galileosky_telemetry_encoder.h"

#include <assert.h>
#include <stdint.h>
#include <string.h>

static uint16_t reference_crc16(const uint8_t *data, size_t length) {
    uint16_t crc = 0xFFFFU;
    size_t index;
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

static void prepare_snapshot(TlTelemetrySnapshot *snapshot) {
    uint8_t index;
    memset(snapshot, 0, sizeof(*snapshot));
    snapshot->format_version = TL_TELEMETRY_SNAPSHOT_VERSION;
    snapshot->channel_count = TL_LOGICAL_CHANNEL_COUNT;
    for (index = 0U; index < TL_LOGICAL_CHANNEL_COUNT; ++index) {
        snapshot->channels[index].logical_index = index;
    }
}

static void prepare_measurement(TlMeasurementCycleMetadata *measurement,
                                uint32_t utc_seconds) {
    memset(measurement, 0, sizeof(*measurement));
    measurement->cycle_id = 42U;
    measurement->cycle_reference_ms = 7000U;
    measurement->utc_seconds = utc_seconds;
    measurement->utc_anchor_generation = 19U;
    measurement->trust_state = TL_RTC_TRUST_TRUSTED;
    measurement->utc_valid = true;
    measurement->utc_trusted = true;
    measurement->ready = true;
}

static TlGalileoskyTelemetryInput make_input(
    const TlTelemetrySnapshot *snapshot,
    const TlMeasurementCycleMetadata *measurement, const char *imei) {
    return (TlGalileoskyTelemetryInput){
        .snapshot = snapshot, .measurement = measurement, .imei = imei};
}

static void make_publishable(TlTelemetrySnapshot *snapshot, uint8_t index,
                             int16_t temperature_x100) {
    TlTelemetryChannel *channel = &snapshot->channels[index];
    channel->enabled = true;
    channel->bound = true;
    channel->valid = true;
    channel->fresh = true;
    channel->temperature_x100 = temperature_x100;
    channel->measurement_timestamp_ms = 7000U;
}

static uint32_t read_u32_le(const uint8_t *input) {
    return (uint32_t)input[0] | ((uint32_t)input[1] << 8U) |
           ((uint32_t)input[2] << 16U) | ((uint32_t)input[3] << 24U);
}

static void test_one_channel_full_golden_vector(void) {
    static const char imei[] = "000000000000000";
    static const uint8_t expected[] = {
        0x01U, 0x1EU, 0x00U, 0x03U,
        '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0',
        0x20U, 0xFFU, 0x60U, 0x0DU, 0x6BU,
        0xFEU, 0x06U, 0x00U, 0x01U, 0x00U, 0xF6U, 0x09U, 0x00U, 0x00U,
        0xA2U, 0x10U
    };
    TlTelemetrySnapshot snapshot;
    TlMeasurementCycleMetadata measurement;
    TlGalileoskyTelemetryInput input;
    uint8_t output[TL_GALILEOSKY_TELEMETRY_MAX_PACKET_SIZE];
    size_t output_size = 99U;

    prepare_snapshot(&snapshot);
    prepare_measurement(&measurement, UINT32_C(1796038911));
    make_publishable(&snapshot, 0U, 2550);
    input = make_input(&snapshot, &measurement, imei);
    assert(tl_galileosky_telemetry_build(&input, output, sizeof(output),
                                           &output_size) == TL_GALILEOSKY_TELEMETRY_OK);
    assert(output_size == sizeof(expected));
    assert(memcmp(output, expected, sizeof(expected)) == 0);
    assert(reference_crc16(output, output_size - 2U) == UINT16_C(0x10A2));
    assert(tl_galileosky_telemetry_crc16(output, output_size - 2U) == UINT16_C(0x10A2));
}

static void test_all_channels_order_temperature_and_repeatability(void) {
    static const char imei[] = "665478817306164";
    static const uint8_t expected[] = {
        0x01U, 0x54U, 0x00U, 0x03U,
        '6', '6', '5', '4', '7', '8', '8', '1', '7', '3', '0', '6', '1', '6', '4',
        0x20U, 0xFFU, 0x60U, 0x0DU, 0x6BU, 0xFEU, 0x3CU, 0x00U,
        0x01U, 0x00U, 0x84U, 0xEAU, 0xFFU, 0xFFU,
        0x02U, 0x00U, 0xFFU, 0xFFU, 0xFFU, 0xFFU,
        0x03U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
        0x04U, 0x00U, 0xF6U, 0x09U, 0x00U, 0x00U,
        0x05U, 0x00U, 0x10U, 0x27U, 0x00U, 0x00U,
        0x06U, 0x00U, 0xD4U, 0x30U, 0x00U, 0x00U,
        0x07U, 0x00U, 0x2EU, 0xFBU, 0xFFU, 0xFFU,
        0x08U, 0x00U, 0x01U, 0x00U, 0x00U, 0x00U,
        0x09U, 0x00U, 0x2AU, 0x00U, 0x00U, 0x00U,
        0x0AU, 0x00U, 0xFFU, 0x7FU, 0x00U, 0x00U,
        0xB1U, 0xCBU};
    static const int16_t temperatures[TL_LOGICAL_CHANNEL_COUNT] = {
        -5500, -1, 0, 2550, 10000, 12500, -1234, 1, 42, 32767};
    TlTelemetrySnapshot snapshot;
    TlTelemetrySnapshot before;
    TlMeasurementCycleMetadata measurement;
    TlGalileoskyTelemetryInput input;
    uint8_t first[TL_GALILEOSKY_TELEMETRY_MAX_PACKET_SIZE];
    uint8_t second[TL_GALILEOSKY_TELEMETRY_MAX_PACKET_SIZE];
    size_t first_size = 0U;
    size_t second_size = 0U;
    size_t offset;
    uint8_t index;

    prepare_snapshot(&snapshot);
    prepare_measurement(&measurement, UINT32_C(1796038911));
    for (index = 0U; index < TL_LOGICAL_CHANNEL_COUNT; ++index) {
        make_publishable(&snapshot, index, temperatures[index]);
    }
    before = snapshot;
    input = make_input(&snapshot, &measurement, imei);
    assert(tl_galileosky_telemetry_build(&input, first, sizeof(first),
                                           &first_size) == TL_GALILEOSKY_TELEMETRY_OK);
    assert(tl_galileosky_telemetry_build(&input, second, sizeof(second),
                                           &second_size) == TL_GALILEOSKY_TELEMETRY_OK);
    assert(first_size == TL_GALILEOSKY_TELEMETRY_MAX_PACKET_SIZE);
    assert(second_size == first_size && memcmp(first, second, first_size) == 0);
    assert(memcmp(first, expected, sizeof(expected)) == 0);
    assert(memcmp(&snapshot, &before, sizeof(snapshot)) == 0);
    assert(first[0] == 0x01U && first[1] == 0x54U && first[2] == 0x00U);
    assert(first[19] == 0x20U && read_u32_le(&first[20]) == measurement.utc_seconds);
    assert(first[24] == 0xFEU && first[25] == 0x3CU && first[26] == 0x00U);
    offset = 27U;
    for (index = 0U; index < TL_LOGICAL_CHANNEL_COUNT; ++index) {
        assert(first[offset] == (uint8_t)(index + 1U) && first[offset + 1U] == 0U);
        assert((int32_t)read_u32_le(&first[offset + 2U]) == temperatures[index]);
        offset += 6U;
    }
    assert(reference_crc16(first, first_size - 2U) == UINT16_C(0xCBB1));
    assert(reference_crc16(first, first_size - 2U) ==
           ((uint16_t)first[first_size - 2U] |
            ((uint16_t)first[first_size - 1U] << 8U)));
}

static void test_channel_filtering_and_no_measurements(void) {
    static const char imei[] = "665478817306164";
    TlTelemetrySnapshot snapshot;
    TlMeasurementCycleMetadata measurement;
    TlGalileoskyTelemetryInput input;
    uint8_t output[TL_GALILEOSKY_TELEMETRY_MAX_PACKET_SIZE];
    size_t output_size = 1U;

    prepare_snapshot(&snapshot);
    prepare_measurement(&measurement, UINT32_C(1796038911));
    make_publishable(&snapshot, 0U, 0);
    make_publishable(&snapshot, 1U, 100);
    snapshot.channels[1].enabled = false;
    make_publishable(&snapshot, 2U, 200);
    snapshot.channels[2].bound = false;
    make_publishable(&snapshot, 3U, 300);
    snapshot.channels[3].valid = false;
    make_publishable(&snapshot, 4U, 400);
    snapshot.channels[4].fresh = false;
    input = make_input(&snapshot, &measurement, imei);
    assert(tl_galileosky_telemetry_build(&input, output, sizeof(output),
                                           &output_size) == TL_GALILEOSKY_TELEMETRY_OK);
    assert(output_size == 35U && output[24] == 0xFEU && output[25] == 6U);
    assert(output[27] == 1U && output[28] == 0U && read_u32_le(&output[29]) == 0U);

    prepare_snapshot(&snapshot);
    memset(output, 0xA5, sizeof(output));
    output_size = 1U;
    input = make_input(&snapshot, &measurement, imei);
    assert(tl_galileosky_telemetry_build(&input, output, sizeof(output),
                                           &output_size) == TL_GALILEOSKY_TELEMETRY_NO_MEASUREMENTS);
    assert(output_size == 0U && output[0] == 0xA5U);
}

static void test_arguments_imei_and_capacity(void) {
    static const char imei[] = "665478817306164";
    static const char bad_luhn[] = "665478817306165";
    static const char non_digit[] = "66547881730616A";
    char unterminated[TL_GALILEOSKY_TELEMETRY_IMEI_BUFFER_SIZE];
    TlTelemetrySnapshot snapshot;
    TlMeasurementCycleMetadata measurement;
    TlGalileoskyTelemetryInput input;
    uint8_t output[TL_GALILEOSKY_TELEMETRY_MAX_PACKET_SIZE];
    size_t output_size = 77U;

    memset(unterminated, '0', sizeof(unterminated));
    prepare_snapshot(&snapshot);
    prepare_measurement(&measurement, UINT32_C(2208988800));
    make_publishable(&snapshot, 0U, -5500);
    memset(output, 0x5A, sizeof(output));
    input = make_input(NULL, &measurement, imei);
    assert(tl_galileosky_telemetry_build(&input, output, sizeof(output),
                                           &output_size) == TL_GALILEOSKY_TELEMETRY_INVALID_ARGUMENT);
    assert(output_size == 0U && output[0] == 0x5AU);
    output_size = 77U;
    input = make_input(&snapshot, &measurement, bad_luhn);
    assert(tl_galileosky_telemetry_build(&input, output, sizeof(output),
                                           &output_size) == TL_GALILEOSKY_TELEMETRY_INVALID_IMEI);
    assert(output_size == 0U && output[0] == 0x5AU);
    output_size = 77U;
    input = make_input(&snapshot, &measurement, non_digit);
    assert(tl_galileosky_telemetry_build(&input, output, sizeof(output),
                                           &output_size) == TL_GALILEOSKY_TELEMETRY_INVALID_IMEI);
    assert(output_size == 0U && output[0] == 0x5AU);
    output_size = 77U;
    input = make_input(&snapshot, &measurement, unterminated);
    assert(tl_galileosky_telemetry_build(&input, output, sizeof(output),
                                           &output_size) == TL_GALILEOSKY_TELEMETRY_INVALID_IMEI);
    assert(output_size == 0U && output[0] == 0x5AU);
    output_size = 77U;
    input = make_input(&snapshot, &measurement, imei);
    measurement.utc_valid = false;
    assert(tl_galileosky_telemetry_build(&input, output, sizeof(output),
                                         &output_size) == TL_GALILEOSKY_TELEMETRY_UNTRUSTED_TIME);
    measurement.utc_valid = true;
    measurement.utc_anchor_generation = 0U;
    assert(tl_galileosky_telemetry_build(&input, output, sizeof(output),
                                         &output_size) == TL_GALILEOSKY_TELEMETRY_INVALID_CYCLE);
    measurement.utc_anchor_generation = 19U;
    measurement.utc_seconds = TL_RTC_TRUST_UNIX_MAX + 1U;
    assert(tl_galileosky_telemetry_build(&input, output, sizeof(output),
                                         &output_size) == TL_GALILEOSKY_TELEMETRY_INVALID_CYCLE);
    prepare_measurement(&measurement, UINT32_C(2208988800));
    assert(tl_galileosky_telemetry_build(&input, output, 34U,
                                           &output_size) == TL_GALILEOSKY_TELEMETRY_INSUFFICIENT_BUFFER);
    assert(output_size == 0U && output[0] == 0x5AU);
    assert(tl_galileosky_telemetry_build(&input, output, 35U,
                                           &output_size) == TL_GALILEOSKY_TELEMETRY_OK);
    assert(output_size == 35U);
}

int main(void) {
    test_one_channel_full_golden_vector();
    test_all_channels_order_temperature_and_repeatability();
    test_channel_filtering_and_no_measurements();
    test_arguments_imei_and_capacity();
    return 0;
}
