#ifndef TL_CHANNEL_SNAPSHOT_H
#define TL_CHANNEL_SNAPSHOT_H
#include "channel_model.h"
typedef struct { TlChannelConfiguration configuration; TlChannelMeasurement measurement; } TlChannelSnapshotRow;
typedef struct { TlDs18b20Rom rom; int16_t temperature_x100; bool present, fresh, assigned; uint8_t channel; } TlPhysicalSensorSnapshot;
typedef struct { uint32_t generation; TlChannelSnapshotRow channels[TL_LOGICAL_CHANNEL_COUNT]; TlPhysicalSensorSnapshot sensors[TL_DS18B20_MAX_DEVICES]; uint8_t sensor_count; } TlChannelSnapshot;
/* The snapshot is a value object: later discovery and measurements do not alter it. */
void tl_channel_snapshot_capture(TlChannelSnapshot *snapshot, const TlChannelModel *model,
                                 const TlDs18b20Service *service, uint32_t generation,
                                 uint32_t now_ms);
#endif
