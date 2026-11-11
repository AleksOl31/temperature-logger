#ifndef TL_CHANNEL_SERVICE_H
#define TL_CHANNEL_SERVICE_H

#include "channel_model.h"
#include "nextion_protocol.h"

#include <stdbool.h>
#include <stdint.h>

typedef enum { TL_BIND_REPLY_OK, TL_BIND_REPLY_DRAFT, TL_BIND_REPLY_COMMITTED,
               TL_BIND_REPLY_BAD_REQUEST, TL_BIND_REPLY_CONFLICT,
               TL_BIND_REPLY_INVALID_ROM, TL_BIND_REPLY_DUPLICATE_ROM,
               TL_BIND_REPLY_UNASSIGNED } TlBindingReplyCode;

typedef struct { uint16_t request_id; TlBindingReplyCode code; bool committed_changed; } TlBindingReply;
typedef struct { TlChannelModel *model; TlBindingReply last; uint32_t last_fingerprint; bool have_last; } TlChannelService;

void tl_channel_service_init(TlChannelService *service, TlChannelModel *model);
TlBindingReply tl_channel_service_handle(TlChannelService *service, const TlNextionEvent *event);

#endif
