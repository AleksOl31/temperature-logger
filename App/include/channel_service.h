#ifndef TL_CHANNEL_SERVICE_H
#define TL_CHANNEL_SERVICE_H

#include "channel_model.h"
#include "nextion_protocol.h"

#include <stdbool.h>
#include <stdint.h>

typedef enum { TL_BIND_REPLY_OK, TL_BIND_REPLY_DRAFT, TL_BIND_REPLY_COMMITTED,
               TL_BIND_REPLY_BAD_REQUEST, TL_BIND_REPLY_CONFLICT,
               TL_BIND_REPLY_INVALID_ROM, TL_BIND_REPLY_DUPLICATE_ROM,
               TL_BIND_REPLY_UNASSIGNED, TL_BIND_REPLY_STORAGE,
               TL_BIND_REPLY_PENDING } TlBindingReplyCode;

typedef enum { TL_CHANNEL_PERSIST_FAILED, TL_CHANNEL_PERSIST_SAVED,
               TL_CHANNEL_PERSIST_PENDING } TlChannelPersistStatus;
typedef TlChannelPersistStatus (*TlChannelPersistFunction)(void *context,
    const TlChannelConfiguration configuration[TL_LOGICAL_CHANNEL_COUNT]);
typedef struct { void *context; TlChannelPersistFunction save; } TlChannelPersistence;

typedef struct { uint16_t request_id; TlBindingReplyCode code; bool committed_changed; } TlBindingReply;
typedef struct {
    TlChannelModel *model;
    TlChannelPersistence persistence;
    TlBindingReply last;
    uint32_t last_fingerprint;
    bool have_last;
    bool commit_pending;
    uint16_t pending_request_id;
    uint32_t pending_fingerprint;
} TlChannelService;

void tl_channel_service_init(TlChannelService *service, TlChannelModel *model);
void tl_channel_service_set_persistence(TlChannelService *service, const TlChannelPersistence *persistence);
TlBindingReply tl_channel_service_handle(TlChannelService *service, const TlNextionEvent *event);
bool tl_channel_service_commit_pending(const TlChannelService *service);
TlBindingReply tl_channel_service_finish_commit(TlChannelService *service);
TlBindingReply tl_channel_service_fail_commit(TlChannelService *service);

#endif
