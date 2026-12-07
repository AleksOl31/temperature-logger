#ifndef TL_UTC_SERVICE_H
#define TL_UTC_SERVICE_H

#include <stdbool.h>
#include <stdint.h>

enum {
    /* UTC,SETCAL,YYYY,MM,DD,hh,mm,ss,nonce fits with UINT32_MAX. */
    TL_UTC_SERVICE_COMMAND_MAX_BYTES = 48U,
    TL_UTC_SERVICE_ARM_WINDOW_MS = 30000U
};

typedef enum {
    TL_UTC_SERVICE_REPLY_INVALID = 0,
    TL_UTC_SERVICE_REPLY_ARMED,
    TL_UTC_SERVICE_REPLY_SET_AUTHORIZED,
    TL_UTC_SERVICE_REPLY_EXPIRED,
    TL_UTC_SERVICE_REPLY_NOT_ARMED,
    TL_UTC_SERVICE_REPLY_NONCE_MISMATCH,
    TL_UTC_SERVICE_REPLY_TIMESTAMP_INVALID,
    TL_UTC_SERVICE_REPLY_CALENDAR_INVALID,
    TL_UTC_SERVICE_REPLY_SYNTAX_ERROR
} TlUtcServiceReplyCode;

typedef struct {
    TlUtcServiceReplyCode code;
    uint32_t nonce;
    uint32_t unix_seconds;
} TlUtcServiceReply;

typedef struct {
    uint32_t generator_state;
    uint32_t nonce;
    uint32_t expires_ms;
    bool armed;
} TlUtcService;

void tl_utc_service_init(TlUtcService *service, uint32_t seed);
TlUtcServiceReply tl_utc_service_handle(TlUtcService *service,
                                        const char *command,
                                        uint32_t now_ms);

#endif /* TL_UTC_SERVICE_H */
