#include "utc_anchor.h"

#include "rtc_trust_core.h"

#include <assert.h>
#include <stdio.h>

int main(void) {
    TlUtcAnchor anchor;
    uint32_t utc;

    tl_utc_anchor_clear(&anchor);
    assert(!tl_utc_anchor_to_unix_seconds(&anchor, 0U, &utc));
    assert(!tl_utc_anchor_update(&anchor, TL_RTC_TRUST_UNIX_MIN, 1000U, false));
    assert(tl_utc_anchor_update(&anchor, UINT32_C(1704067199), 1000U, true));
    assert(anchor.generation == 1U);
    assert(tl_utc_anchor_to_unix_seconds(&anchor, 1000U, &utc));
    assert(utc == UINT32_C(1704067199));
    assert(tl_utc_anchor_to_unix_seconds(&anchor, 2000U, &utc));
    assert(utc == UINT32_C(1704067200));
    assert(tl_utc_anchor_to_unix_seconds(&anchor, 500U, &utc));
    assert(utc == UINT32_C(1704067198));

    /* 2024 is leap: 2024-02-29 00:00:00 UTC plus one day. */
    assert(tl_utc_anchor_update(&anchor, UINT32_C(1709164800), 2500U, true));
    assert(tl_utc_anchor_to_unix_seconds(&anchor, 2500U + 86400000U, &utc));
    assert(utc == UINT32_C(1709251200));

    assert(tl_utc_anchor_update(&anchor, UINT32_C(1704067205), 3000U, true));
    assert(anchor.generation == 3U);
    assert(tl_utc_anchor_to_unix_seconds(&anchor, 3000U, &utc));
    assert(utc == UINT32_C(1704067205));
    assert(!tl_utc_anchor_to_unix_seconds(&anchor,
                                           3000U + TL_UTC_ANCHOR_MAX_AGE_MS + 1U,
                                           &utc));

    assert(tl_utc_anchor_update(&anchor, TL_RTC_TRUST_UNIX_MIN + 10U,
                                UINT32_MAX - 500U, true));
    assert(tl_utc_anchor_to_unix_seconds(&anchor, 700U, &utc));
    assert(utc == TL_RTC_TRUST_UNIX_MIN + 11U);
    assert(!tl_utc_anchor_update(&anchor, TL_RTC_TRUST_UNIX_MAX + 1U, 0U, true));
    tl_utc_anchor_clear(&anchor);
    assert(!tl_utc_anchor_to_unix_seconds(&anchor, 0U, &utc));
    puts("utc anchor: 10 scenarios passed");
    return 0;
}
