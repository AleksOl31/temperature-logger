#ifndef TL_NEXTION_SNAPSHOT_TRANSFER_H
#define TL_NEXTION_SNAPSHOT_TRANSFER_H

#include "channel_snapshot.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { TL_NEXTION_SNAPSHOT_COMMAND_CAPACITY = 80U };

typedef enum {
    TL_NEXTION_SNAPSHOT_IDLE,
    TL_NEXTION_SNAPSHOT_ACTIVE,
    TL_NEXTION_SNAPSHOT_COMPLETE,
    TL_NEXTION_SNAPSHOT_ABORTED
} TlNextionSnapshotState;

/* Serialises a frozen snapshot one instruction at a time.  The caller must
   acknowledge a returned instruction before asking for the next one. */
typedef struct {
    TlChannelSnapshot snapshot;
    uint16_t request_id;
    uint16_t step;
    bool waiting_ack;
    TlNextionSnapshotState state;
} TlNextionSnapshotTransfer;

void tl_nextion_snapshot_transfer_start(TlNextionSnapshotTransfer *transfer,
                                        const TlChannelSnapshot *snapshot,
                                        uint16_t request_id);
bool tl_nextion_snapshot_transfer_next(TlNextionSnapshotTransfer *transfer,
                                       char output[TL_NEXTION_SNAPSHOT_COMMAND_CAPACITY]);
void tl_nextion_snapshot_transfer_ack(TlNextionSnapshotTransfer *transfer);
void tl_nextion_snapshot_transfer_abort(TlNextionSnapshotTransfer *transfer);
bool tl_nextion_snapshot_transfer_active(const TlNextionSnapshotTransfer *transfer);

#endif
