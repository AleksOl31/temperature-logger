#include "utc_service.h"

#include "rtc_adapter.h"
#include "rtc_trust_core.h"

#include <stddef.h>
#include <string.h>

static uint32_t tl_utc_service_next_nonce(TlUtcService *service) {
    uint32_t value = service->generator_state;
    value ^= value << 13U;
    value ^= value >> 17U;
    value ^= value << 5U;
    if (value == 0U) value = UINT32_C(0xA5C31E27);
    service->generator_state = value;
    return value;
}

static bool tl_utc_service_expired(const TlUtcService *service, uint32_t now_ms) {
    return service == NULL || !service->armed ||
           (uint32_t)(now_ms - service->expires_ms) < UINT32_C(0x80000000);
}

static bool tl_utc_service_decimal(const char **text, uint32_t *value) {
    uint64_t parsed = 0U;
    const char *cursor = *text;
    if (cursor == NULL || *cursor < '0' || *cursor > '9') return false;
    while (*cursor >= '0' && *cursor <= '9') {
        parsed = parsed * 10U + (uint32_t)(*cursor - '0');
        if (parsed > UINT32_MAX) return false;
        ++cursor;
    }
    *text = cursor;
    *value = (uint32_t)parsed;
    return true;
}

static bool tl_utc_service_separator(const char **text) {
    if (text == NULL || *text == NULL || **text != ',') return false;
    ++*text;
    return true;
}

static bool tl_utc_service_calendar(const char *text, uint32_t *unix_seconds,
                                    uint32_t *nonce) {
    TlRtcCalendar calendar = {0};
    const char *cursor = text;
    uint32_t value;

    if (!tl_utc_service_decimal(&cursor, &value) || !tl_utc_service_separator(&cursor))
        return false;
    if (value > UINT16_MAX) return false;
    calendar.year = (uint16_t)value;
    if (!tl_utc_service_decimal(&cursor, &value) || !tl_utc_service_separator(&cursor))
        return false;
    if (value > UINT8_MAX) return false;
    calendar.month = (uint8_t)value;
    if (!tl_utc_service_decimal(&cursor, &value) || !tl_utc_service_separator(&cursor))
        return false;
    if (value > UINT8_MAX) return false;
    calendar.day = (uint8_t)value;
    if (!tl_utc_service_decimal(&cursor, &value) || !tl_utc_service_separator(&cursor))
        return false;
    if (value > UINT8_MAX) return false;
    calendar.hour = (uint8_t)value;
    if (!tl_utc_service_decimal(&cursor, &value) || !tl_utc_service_separator(&cursor))
        return false;
    if (value > UINT8_MAX) return false;
    calendar.minute = (uint8_t)value;
    if (!tl_utc_service_decimal(&cursor, &value) || !tl_utc_service_separator(&cursor))
        return false;
    if (value > UINT8_MAX) return false;
    calendar.second = (uint8_t)value;
    if (!tl_utc_service_decimal(&cursor, nonce) || *cursor != '\0') return false;
    return tl_rtc_calendar_to_unix_seconds(&calendar, unix_seconds);
}

void tl_utc_service_init(TlUtcService *service, uint32_t seed) {
    if (service == NULL) return;
    memset(service, 0, sizeof(*service));
    service->generator_state = seed == 0U ? UINT32_C(0x6D2B79F5) : seed;
}

TlUtcServiceReply tl_utc_service_handle(TlUtcService *service,
                                        const char *command,
                                        uint32_t now_ms) {
    TlUtcServiceReply reply = {TL_UTC_SERVICE_REPLY_INVALID, 0U, 0U};
    const char *cursor;
    uint32_t unix_seconds;
    uint32_t nonce;
    bool expired;
    if (service == NULL || command == NULL ||
        strlen(command) >= TL_UTC_SERVICE_COMMAND_MAX_BYTES) {
        reply.code = TL_UTC_SERVICE_REPLY_SYNTAX_ERROR;
        return reply;
    }
    expired = service->armed && tl_utc_service_expired(service, now_ms);
    if (strcmp(command, "UTC,ARM") == 0) {
        service->nonce = tl_utc_service_next_nonce(service);
        service->expires_ms = now_ms + TL_UTC_SERVICE_ARM_WINDOW_MS;
        service->armed = true;
        reply.code = TL_UTC_SERVICE_REPLY_ARMED;
        reply.nonce = service->nonce;
        return reply;
    }
    if (strncmp(command, "UTC,SET,", 8U) != 0 &&
        strncmp(command, "UTC,SETCAL,", 11U) != 0) {
        reply.code = TL_UTC_SERVICE_REPLY_SYNTAX_ERROR;
        return reply;
    }
    if (expired) {
        service->armed = false;
        reply.code = TL_UTC_SERVICE_REPLY_EXPIRED;
        return reply;
    }
    if (!service->armed) {
        reply.code = TL_UTC_SERVICE_REPLY_NOT_ARMED;
        return reply;
    }
    /* Every complete SET attempt consumes the one-time authorization. */
    service->armed = false;
    if (strncmp(command, "UTC,SETCAL,", 11U) == 0) {
        cursor = command + 11U;
        if (!tl_utc_service_calendar(cursor, &unix_seconds, &nonce)) {
            reply.code = TL_UTC_SERVICE_REPLY_CALENDAR_INVALID;
            return reply;
        }
    } else {
        cursor = command + 8U;
        if (!tl_utc_service_decimal(&cursor, &unix_seconds) ||
            !tl_utc_service_separator(&cursor) ||
            !tl_utc_service_decimal(&cursor, &nonce) || *cursor != '\0') {
            reply.code = TL_UTC_SERVICE_REPLY_SYNTAX_ERROR;
            return reply;
        }
    }
    if (nonce != service->nonce) {
        reply.code = TL_UTC_SERVICE_REPLY_NONCE_MISMATCH;
        return reply;
    }
    if (!tl_rtc_trust_unix_seconds_is_representable(unix_seconds)) {
        reply.code = TL_UTC_SERVICE_REPLY_TIMESTAMP_INVALID;
        return reply;
    }
    reply.code = TL_UTC_SERVICE_REPLY_SET_AUTHORIZED;
    reply.unix_seconds = unix_seconds;
    return reply;
}
