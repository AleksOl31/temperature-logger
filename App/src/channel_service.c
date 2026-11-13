#include "channel_service.h"

#include <stddef.h>
#include <string.h>

static TlBindingReplyCode map_result(TlChannelResult result) {
    switch (result) {
    case TL_CHANNEL_RESULT_OK: return TL_BIND_REPLY_DRAFT;
    case TL_CHANNEL_RESULT_INVALID_ROM: return TL_BIND_REPLY_INVALID_ROM;
    case TL_CHANNEL_RESULT_DUPLICATE_ROM: return TL_BIND_REPLY_DUPLICATE_ROM;
    case TL_CHANNEL_RESULT_UNASSIGNED: return TL_BIND_REPLY_UNASSIGNED;
    case TL_CHANNEL_RESULT_ALREADY_ASSIGNED: return TL_BIND_REPLY_CONFLICT;
    default: return TL_BIND_REPLY_BAD_REQUEST;
    }
}
void tl_channel_service_init(TlChannelService *service, TlChannelModel *model) {
    memset(service, 0, sizeof(*service)); service->model = model;
}
void tl_channel_service_set_persistence(TlChannelService *service, const TlChannelPersistence *persistence) {
    if (service == NULL) return;
    memset(&service->persistence, 0, sizeof(service->persistence));
    if (persistence != NULL) service->persistence = *persistence;
}
static uint32_t fingerprint(const TlNextionEvent *event) {
    uint32_t value = 2166136261U;
    const uint8_t *bytes = (const uint8_t *)event;
    /* Exclude the callback-independent kind and request ID so reuse of the
       same ID with distinct arguments is detected explicitly below. */
    for (size_t i = offsetof(TlNextionEvent, binding_action); i < sizeof(*event); ++i)
        value = (value ^ bytes[i]) * 16777619U;
    return value;
}
TlBindingReply tl_channel_service_handle(TlChannelService *service, const TlNextionEvent *event) {
    TlBindingReply reply = { .request_id = event == NULL ? 0U : event->request_id,
                             .code = TL_BIND_REPLY_BAD_REQUEST, .committed_changed = false };
    TlChannelResult result;
    if (service == NULL || service->model == NULL || event == NULL ||
        event->kind != TL_NEXTION_EVENT_BINDING || event->request_id == 0U) return reply;
    if (service->commit_pending) {
        if (event->request_id == service->pending_request_id &&
            fingerprint(event) == service->pending_fingerprint) return service->last;
        reply.code = TL_BIND_REPLY_CONFLICT;
        return reply;
    }
    if (service->have_last && service->last.request_id == event->request_id) {
        if (service->last_fingerprint == fingerprint(event)) return service->last;
        reply.code = TL_BIND_REPLY_CONFLICT;
        return reply;
    }
    switch (event->binding_action) {
    case TL_NEXTION_BIND_BEGIN: tl_channel_begin_draft(service->model); reply.code = TL_BIND_REPLY_OK; break;
    case TL_NEXTION_BIND_COMMIT:
        result = service->model->draft_active ?
            tl_channel_validate_configuration(service->model->draft) : TL_CHANNEL_RESULT_DRAFT_INACTIVE;
        if (result != TL_CHANNEL_RESULT_OK) { reply.code = map_result(result); break; }
        if (service->persistence.save != NULL) {
            TlChannelPersistStatus persist = service->persistence.save(service->persistence.context,
                                                                         service->model->draft);
            if (persist == TL_CHANNEL_PERSIST_PENDING) {
                reply.code = TL_BIND_REPLY_PENDING;
                service->commit_pending = true;
                service->pending_request_id = event->request_id;
                service->pending_fingerprint = fingerprint(event);
                break;
            }
            if (persist != TL_CHANNEL_PERSIST_SAVED) {
                reply.code = TL_BIND_REPLY_STORAGE; break;
            }
        }
        result = tl_channel_apply_draft(service->model); reply.code = map_result(result);
        if (result == TL_CHANNEL_RESULT_OK) { reply.code = TL_BIND_REPLY_COMMITTED; reply.committed_changed = true; }
        break;
    case TL_NEXTION_BIND_CANCEL: tl_channel_cancel_draft(service->model); reply.code = TL_BIND_REPLY_OK; break;
    case TL_NEXTION_BIND_ASSIGN: result = tl_channel_draft_assign(service->model, (uint8_t)(event->channel - 1U), &event->rom, false); reply.code = map_result(result); break;
    case TL_NEXTION_BIND_REPLACE: result = tl_channel_draft_assign(service->model, (uint8_t)(event->channel - 1U), &event->rom, true); reply.code = map_result(result); break;
    case TL_NEXTION_BIND_REMOVE: result = tl_channel_draft_remove(service->model, (uint8_t)(event->channel - 1U)); reply.code = map_result(result); break;
    case TL_NEXTION_BIND_ENABLE: result = tl_channel_draft_set_enabled(service->model, (uint8_t)(event->channel - 1U), event->value != 0U); reply.code = map_result(result); break;
    case TL_NEXTION_BIND_NAME: result = tl_channel_draft_set_name(service->model, (uint8_t)(event->channel - 1U), event->name, strlen((const char *)event->name)); reply.code = map_result(result); break;
    default: break;
    }
    service->last = reply; service->last_fingerprint = fingerprint(event); service->have_last = true; return reply;
}

bool tl_channel_service_commit_pending(const TlChannelService *service) {
    return service != NULL && service->commit_pending;
}

static TlBindingReply tl_channel_service_complete_pending(TlChannelService *service,
                                                          bool persist_ok) {
    TlBindingReply reply = { 0U, TL_BIND_REPLY_STORAGE, false };
    TlChannelResult result;
    if (service == NULL || !service->commit_pending || service->model == NULL) return reply;
    reply.request_id = service->pending_request_id;
    service->commit_pending = false;
    if (persist_ok && service->persistence.save != NULL &&
        service->persistence.save(service->persistence.context, service->model->draft) ==
            TL_CHANNEL_PERSIST_SAVED) {
        result = tl_channel_apply_draft(service->model);
        if (result == TL_CHANNEL_RESULT_OK) {
            reply.code = TL_BIND_REPLY_COMMITTED;
            reply.committed_changed = true;
        } else {
            reply.code = map_result(result);
        }
    }
    service->last = reply;
    service->last_fingerprint = service->pending_fingerprint;
    service->have_last = true;
    return reply;
}

TlBindingReply tl_channel_service_finish_commit(TlChannelService *service) {
    return tl_channel_service_complete_pending(service, true);
}

TlBindingReply tl_channel_service_fail_commit(TlChannelService *service) {
    return tl_channel_service_complete_pending(service, false);
}
