#include "rtc_trust_core.h"

#include <string.h>

static uint32_t crc32_byte(uint32_t crc, uint8_t byte) {
    crc ^= byte;
    for (uint8_t bit = 0U; bit < 8U; ++bit) {
        crc = (crc & 1U) != 0U ? (crc >> 1U) ^ UINT32_C(0xEDB88320) : crc >> 1U;
    }
    return crc;
}

static uint32_t crc32_word(uint32_t crc, uint32_t word) {
    for (uint8_t index = 0U; index < 4U; ++index) {
        crc = crc32_byte(crc, (uint8_t)(word >> (index * 8U)));
    }
    return crc;
}

static bool observation_is_valid(const TlRtcTrustObservation *observation) {
    return observation != NULL && observation->clock_ready &&
           observation->calendar_valid &&
           tl_rtc_trust_unix_seconds_is_representable(observation->unix_seconds);
}

static bool utc_progress_is_plausible(uint32_t before_seconds,
                                      uint32_t before_ms,
                                      uint32_t current_seconds,
                                      uint32_t current_ms) {
    uint32_t elapsed_ms = current_ms - before_ms;
    uint32_t elapsed_seconds = elapsed_ms / 1000U;
    uint32_t maximum_progress = elapsed_seconds + 2U;

    return current_seconds >= before_seconds &&
           current_seconds - before_seconds <= maximum_progress;
}

bool tl_rtc_trust_unix_seconds_is_representable(uint32_t unix_seconds) {
    return unix_seconds >= TL_RTC_TRUST_UNIX_MIN &&
           unix_seconds <= TL_RTC_TRUST_UNIX_MAX;
}

uint32_t tl_rtc_trust_metadata_crc32(const TlRtcTrustMetadata *metadata) {
    uint32_t crc = UINT32_C(0xFFFFFFFF);

    if (metadata == NULL) return 0U;
    crc = crc32_word(crc, metadata->marker);
    crc = crc32_word(crc, metadata->set_unix_seconds);
    crc = crc32_word(crc, UINT32_C(0xC1A0A401));
    return ~crc;
}

void tl_rtc_trust_metadata_prepare(TlRtcTrustMetadata *metadata,
                                   uint32_t set_unix_seconds) {
    if (metadata == NULL) return;
    metadata->marker = TL_RTC_TRUST_METADATA_MARKER;
    metadata->set_unix_seconds = set_unix_seconds;
    metadata->crc32 = tl_rtc_trust_metadata_crc32(metadata);
}

bool tl_rtc_trust_metadata_is_valid(const TlRtcTrustMetadata *metadata) {
    return metadata != NULL && metadata->marker == TL_RTC_TRUST_METADATA_MARKER &&
           tl_rtc_trust_unix_seconds_is_representable(metadata->set_unix_seconds) &&
           metadata->crc32 == tl_rtc_trust_metadata_crc32(metadata);
}

void tl_rtc_trust_init(TlRtcTrustCore *core,
                       const TlRtcTrustMetadata *metadata,
                       const TlRtcTrustObservation *observation) {
    if (core == NULL) return;
    memset(core, 0, sizeof(*core));
    core->state = TL_RTC_TRUST_UNTRUSTED;
    if (!observation_is_valid(observation) || !tl_rtc_trust_metadata_is_valid(metadata) ||
        observation->unix_seconds < metadata->set_unix_seconds) {
        return;
    }
    core->state = TL_RTC_TRUST_VERIFYING;
    core->verification_started_ms = observation->monotonic_ms;
    core->verification_unix_seconds = observation->unix_seconds;
    core->last_monotonic_ms = observation->monotonic_ms;
    core->last_unix_seconds = observation->unix_seconds;
    core->last_progress_monotonic_ms = observation->monotonic_ms;
}

void tl_rtc_trust_poll(TlRtcTrustCore *core,
                       const TlRtcTrustObservation *observation) {
    uint32_t elapsed_ms;
    uint32_t previous_unix_seconds;

    if (core == NULL || observation == NULL ||
        core->state == TL_RTC_TRUST_UNINITIALIZED ||
        core->state == TL_RTC_TRUST_UNTRUSTED || core->state == TL_RTC_TRUST_FAULT) {
        return;
    }
    if (!observation_is_valid(observation) ||
        !utc_progress_is_plausible(core->last_unix_seconds,
                                   core->last_monotonic_ms,
                                   observation->unix_seconds,
                                   observation->monotonic_ms)) {
        core->state = TL_RTC_TRUST_FAULT;
        return;
    }

    previous_unix_seconds = core->last_unix_seconds;
    if (observation->unix_seconds > previous_unix_seconds) {
        core->last_progress_monotonic_ms = observation->monotonic_ms;
    }
    core->last_monotonic_ms = observation->monotonic_ms;
    core->last_unix_seconds = observation->unix_seconds;
    if (core->state == TL_RTC_TRUST_TRUSTED) {
        if (observation->unix_seconds == previous_unix_seconds &&
            (uint32_t)(observation->monotonic_ms -
                       core->last_progress_monotonic_ms) >=
                TL_RTC_TRUST_VERIFY_TIMEOUT_MS) {
            core->state = TL_RTC_TRUST_UNTRUSTED;
        }
        return;
    }

    elapsed_ms = observation->monotonic_ms - core->verification_started_ms;
    if (elapsed_ms < TL_RTC_TRUST_VERIFY_MIN_MS) return;
    if (observation->unix_seconds > core->verification_unix_seconds) {
        core->state = TL_RTC_TRUST_TRUSTED;
    } else if (elapsed_ms >= TL_RTC_TRUST_VERIFY_TIMEOUT_MS) {
        core->state = TL_RTC_TRUST_UNTRUSTED;
    }
}

bool tl_rtc_trust_is_trusted(const TlRtcTrustCore *core) {
    return core != NULL && core->state == TL_RTC_TRUST_TRUSTED;
}
