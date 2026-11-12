#ifndef TL_CHANNEL_SERVICE_H
#define TL_CHANNEL_SERVICE_H

#include "channel_model.h"
#include "nextion_protocol.h"

#include <stdbool.h>
#include <stdint.h>

typedef enum { TL_BIND_REPLY_OK, TL_BIND_REPLY_DRAFT, TL_BIND_REPLY_COMMITTED,
               TL_BIND_REPLY_BAD_REQUEST, TL_BIND_REPLY_CONFLICT,
               TL_BIND_REPLY_INVALID_ROM, TL_BIND_REPLY_DUPLICATE_ROM,
               TL_BIND_REPLY_UNASSIGNED, TL_BIND_REPLY_STORAGE } TlBindingReplyCode;

typedef bool (*TlChannelPersistFunction)(void *context,
    const TlChannelConfiguration configuration[TL_LOGICAL_CHANNEL_COUNT]);
typedef struct { void *context; TlChannelPersistFunction save; } TlChannelPersistence;

typedef struct { uint16_t request_id; TlBindingReplyCode code; bool committed_changed; } TlBindingReply;
typedef struct { TlChannelModel *model; TlChannelPersistence persistence; TlBindingReply last; uint32_t last_fingerprint; bool have_last; } TlChannelService;

void tl_channel_service_init(TlChannelService *service, TlChannelModel *model);
void tl_channel_service_set_persistence(TlChannelService *service, const TlChannelPersistence *persistence);
TlBindingReply tl_channel_service_handle(TlChannelService *service, const TlNextionEvent *event);

#endif
