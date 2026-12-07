# Stage 4C.5-G1 — Galileosky Packet Builder

## Назначение

`galileosky_telemetry_encoder` является Packet Builder Stage G1. Он не
управляет UART6/RS-485 и не считывает RTC или `HAL_GetTick()`: все входы
передаются вызывающим кодом как immutable data.

```c
typedef struct {
    const TlTelemetrySnapshot *snapshot;
    const TlMeasurementCycleMetadata *measurement;
    const char *imei;
} TlGalileoskyTelemetryInput;

TlGalileoskyTelemetryEncodeStatus tl_galileosky_telemetry_build(
    const TlGalileoskyTelemetryInput *input, uint8_t *output,
    size_t output_capacity, size_t *out_size);
```

`imei` поступает из уже инициализированного `DeviceIdentity`; Builder проверяет
15 ASCII-цифр и Луна, но не генерирует идентификатор. `measurement` — metadata
завершённого общего Convert T. Timestamp не является временем построения либо
передачи пакета.

## Wire format

```text
01 | payload_length:uint16 LE |
03 | imei[15 ASCII] |
20 | unix_utc:uint32 LE |
FE | extended_length:uint16 LE |
  repeated (tag_id:uint16 LE | temperature_x100:int32 LE) |
crc16_ibm:uint16 LE
```

CRC: initial `0xFFFF`, reflected polynomial `0xA001`, over every byte before
CRC; CRC itself is little-endian. The archive bit is clear. Temperature channel
`logical_index` 0…9 maps to extended tag `0x0001`…`0x000A` and MODBUS index
0…9 without rescaling. A value is signed `int32` Celsius × 100.

## Admission policy

A timestamped packet is built only if the cycle is ready, has nonzero
`cycle_id` and anchor generation, `utc_valid`, `utc_trusted`,
`TL_RTC_TRUST_TRUSTED`, and UTC in 2020…2099. Every emitted channel must be
enabled, bound, valid, fresh and have `measurement_timestamp_ms` exactly equal
to `measurement.cycle_reference_ms`. Disabled, unbound, absent, CRC-failed,
stale and prior-cycle values omit their tag; `0 C` remains an ordinary valid
value. With no eligible tag the result is `NO_MEASUREMENTS`.

No technical date, zero time or current RTC is substituted on rejection.
`UNTRUSTED_TIME` and `INVALID_CYCLE` distinguish the caller-visible refusal.

## Golden vectors

One channel, IMEI `000000000000000`, UTC `1796038911`, +25.50 C:

```text
01 1E 00 03 30 30 30 30 30 30 30 30 30 30 30 30 30 30 30
20 FF 60 0D 6B FE 06 00 01 00 F6 09 00 00 A2 10
```

Ten-channel vector, IMEI `665478817306164`, UTC `1796038911`:

```text
01 54 00 03 36 36 35 34 37 38 38 31 37 33 30 36 31 36 34 20 FF 60 0D 6B FE 3C 00
01 00 84 EA FF FF 02 00 FF FF FF FF 03 00 00 00 00 00 04 00 F6 09 00 00
05 00 10 27 00 00 06 00 D4 30 00 00 07 00 2E FB FF FF 08 00 01 00 00 00
09 00 2A 00 00 00 0A 00 FF 7F 00 00 B1 CB
```

The one-channel packet is 35 B (`CRC=0x10A2`); ten channels are 89 B
(`CRC=0xCBB1`). Both are below the 256-B RS-485 transport frame limit.

## Server compatibility

The compatibility harness `tests/host/galileosky_server_compat.cpp` is built
against the existing `galileoAsio` `libgalileo_core.a`, without server changes.
It feeds the ten-channel golden vector to the real `PacketParser` and then
`TelemetryParser`, checking IMEI, timestamp and MODBUS slots 0…9.

Stage G1 does not create a sender, retry policy, ACK handler or USART6 traffic.
