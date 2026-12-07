#ifndef TL_RTC_TRUST_CORE_H
#define TL_RTC_TRUST_CORE_H

#include <stdbool.h>
#include <stdint.h>

/* BKP0R..BKP2R contract.  Hardware code must write marker=0 first, then
 * unix_seconds, crc32 and the committed marker last. */
#define TL_RTC_TRUST_METADATA_MARKER UINT32_C(0x544C5401)
#define TL_RTC_TRUST_UNIX_MIN UINT32_C(1577836800) /* 2020-01-01 UTC */
#define TL_RTC_TRUST_UNIX_MAX UINT32_C(4102444799) /* 2099-12-31 23:59:59 */

enum {
    TL_RTC_TRUST_VERIFY_MIN_MS = 1200U,
    TL_RTC_TRUST_VERIFY_TIMEOUT_MS = 2200U
};

typedef struct {
    uint32_t marker;
    uint32_t set_unix_seconds;
    uint32_t crc32;
} TlRtcTrustMetadata;

typedef struct {
    bool clock_ready;
    bool calendar_valid;
    uint32_t unix_seconds;
    uint32_t monotonic_ms;
} TlRtcTrustObservation;

typedef enum {
    TL_RTC_TRUST_UNINITIALIZED = 0,
    TL_RTC_TRUST_UNTRUSTED,
    TL_RTC_TRUST_VERIFYING,
    TL_RTC_TRUST_TRUSTED,
    TL_RTC_TRUST_FAULT
} TlRtcTrustState;

typedef struct {
    TlRtcTrustState state;
    uint32_t verification_started_ms;
    uint32_t verification_unix_seconds;
    uint32_t last_monotonic_ms;
    uint32_t last_unix_seconds;
    uint32_t last_progress_monotonic_ms;
} TlRtcTrustCore;

uint32_t tl_rtc_trust_metadata_crc32(const TlRtcTrustMetadata *metadata);
void tl_rtc_trust_metadata_prepare(TlRtcTrustMetadata *metadata,
                                   uint32_t set_unix_seconds);
bool tl_rtc_trust_metadata_is_valid(const TlRtcTrustMetadata *metadata);
bool tl_rtc_trust_unix_seconds_is_representable(uint32_t unix_seconds);

void tl_rtc_trust_init(TlRtcTrustCore *core,
                       const TlRtcTrustMetadata *metadata,
                       const TlRtcTrustObservation *observation);
void tl_rtc_trust_poll(TlRtcTrustCore *core,
                       const TlRtcTrustObservation *observation);
bool tl_rtc_trust_is_trusted(const TlRtcTrustCore *core);

#endif /* TL_RTC_TRUST_CORE_H */
