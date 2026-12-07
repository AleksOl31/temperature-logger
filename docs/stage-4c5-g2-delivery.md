# Stage 4C.5-G2-A — доставка Galileosky через Stage 4A RS-485

## Граница и поток данных

```text
DS18B20 cycle_finished
  -> MeasurementCycle.finish
  -> TelemetrySnapshot.capture_cycle
  -> Galileosky Packet Builder
  -> TlGalileoskyDelivery (2 packet RAM queue)
  -> TlRs485Transport (Stage 4A copy queue)
  -> USART6 / MAX3485
```

Пакет создаётся ровно в callback `cycle_finished`, после последнего чтения ROM.
`MeasurementCycle` уже содержит UTC и anchor generation, зафиксированные при
первом foreground-подтверждении общего Convert T. `capture_cycle` исключает
значения предыдущего или неполного цикла. Обновление Nextion и периодический
snapshot store не являются триггерами доставки.

## Очередь и асинхронность

`TlGalileoskyDelivery` имеет две статические ячейки до 89 B. Переполненная
очередь отклоняет **новый** пакет и увеличивает `queue_overflow` и
`packets_dropped`; старые пакеты не перезаписываются. После successful build
пакет immutable: Stage 4A ещё раз копирует его в свою статическую очередь до
начала `HAL_UART_Transmit_IT`.

Delivery-service не вызывает blocking UART API. Stage 4A продолжает владеть
PB4 DE//RE и возвращает MAX3485 в RX только после HAL UART TC, то есть после
последнего стоп-бита. Ошибка старта либо physical TX timeout от Stage 4A
удаляет текущий delivery packet; бесконечных повторов нет.

## ACK сервера

Текущий Galileo Server формирует подтверждение только после
`PacketHandleStatus::kAccepted`:

```text
02 | packet_crc16_lo | packet_crc16_hi
```

Это подтверждает durable staging на сервере, но не последующий commit в
PostgreSQL. Delivery-service принимает только ACK, CRC которого совпадает с
CRC активного пакета. Неверный ACK не меняет состояние и учитывается в
`invalid_ack`; timeout 5 s удаляет активный packet и учитывается в
`ack_timeout` и `packets_dropped`. Не-ACK bytes игнорируются и не могут
повредить TX state.

## UTC policy

Builder допускает packet только с trusted metadata конкретного completed
cycle. Потеря RTC trust после successful build не меняет уже созданный packet:
его timestamp остаётся доказанно trusted на момент измерения. Новый цикл при
недоверенном UTC будет отклонён; текущий RTC не читается и timestamp не
пересчитывается при отправке.

## Изоляция аппаратной передачи

`TL_ENABLE_GALILEOSKY_TX` имеет default `OFF`. Поэтому normal, observe-only и
UTC Setup firmware инициализируют только passive Stage 4A receiver и не
создают Galileosky packets для USART6. Feature mutually exclusive с H1/H2
RS-485 test modes.

Отдельный G2-H image должен собираться только с явным:

```text
-DTL_ENABLE_GALILEOSKY_TX=ON
```

В этом образе read-only GDB symbol
`tl_galileosky_delivery_diag_snapshot` содержит счётчики delivery-service.
Он не выполняет действий сам по себе; Flash installation и network transfer
остаются отдельными разрешёнными аппаратными этапами.

## План G2-H

1. До установки проверить RS-485 A/B/GND, питание MAX3485 и USART6 115200 8N1.
2. Проверить прозрачный TCP режим USR-DR164, IP/port Galileo Server и
   регистрацию UID-derived IMEI `665478817306164`.
3. Убедиться в `RTC TRUSTED` до первого measurement cycle.
4. Отдельно разрешить установку именно G2-H BIN, Reset/Run и сетевую передачу.
5. Наблюдать server packet, ACK `02+CRC`, counters и durable staged record;
   не отождествлять ACK с PostgreSQL commit.
6. При отсутствии ACK сохранить read-only diagnostics; не выполнять
   автоматические retry, Reset или перепрошивку.
