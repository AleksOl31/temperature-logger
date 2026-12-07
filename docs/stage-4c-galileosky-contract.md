# Stage 4C — контракт температурной телеметрии Galileosky

Статус: проект по результатам аудита; production-код на этом этапе не создавался.

## Границы и термины

Регистратор передаёт собственный бинарный пакет **Galileosky** по тракту
`STM32F446RE → USART6 → MAX3485 → RS-485 → USR-DR164 → TCP → Galileo Server`.
USR-DR164 — прозрачный мост. MODBUS в этом документе означает семейство
расширенных тегов протокола Galileosky, а не Modbus RTU: не используются адрес
ведомого, function code, RTU-CRC, регистровый опрос или преобразование RTU/TCP.

Ниже пометки имеют строгий смысл:

- **Подтверждено исходниками** — поведение текущего Galileo Server.
- **Подтверждено тестами** — следует покрыть существующими либо новыми тестами;
  отдельного нового теста на P0 не создавалось.
- **Предложение** — контракт для будущей реализации Stage 4C.
- **Требует решения** — параметр, который нельзя безопасно выбрать вместо
  владельца системы.

## Аудированная версия сервера

**Подтверждено исходниками.** Изучен чистый локальный репозиторий
`D:\Projects_VSCode\galileoAsio`, ветка `master`, commit
`f9e9c93f2440c2ac95c4dd292e08f448676782a2`
(`RC Server-T2: добавлены записи в .gitignore`, 2026-11-23). Сервер использует
C++20, Boost.Asio и PostgreSQL. Изменения в сервер, БД и их Git-репозиторий не
вносились.

| Участок | Файл и ключевые элементы | Фактическая роль |
| --- | --- | --- |
| TCP-сеанс | `src/server/tcp_session.cpp:227–270`, `HandlePacketCompletion`, `QueueConfirmation` | Принимает поток, передаёт выделенный пакет обработчику, ставит ACK в очередь только после `kAccepted`. |
| Рамка | `src/protocol/packet_parser.cpp:34–98`, `PacketParser::Parse`; `include/galileo/protocol/packet_parser.h:39–41` | Проверяет заголовок, little-endian длину, границы и CRC16; максимум пакета 8192 B, payload — 8187 B. |
| Обычные и расширенные теги | `include/galileo/protocol/tag_parser-inl.h:146–199`, `TagParser::ParseExtendedSection`; `src/protocol/tag_table.cpp:96–100`; `src/protocol/extended_tag_table.cpp:142–180` | Разбирает tag `0xFE`, размер секции и последовательность `id:uint16 LE + payload` строго по таблице дескрипторов. |
| Модель | `src/protocol/tag_decoder.cpp:1310–1318`; `src/protocol/telemetry_builder.cpp:310–313`; `include/galileo/protocol/telemetry_record.h:113,287–291` | Декодирует теги в `TelemetryRecord`, содержащий 64 опциональных MODBUS-значения. |
| Идентификация | `src/protocol/imei_extractor.cpp:12–72`; `src/application/telemetry_packet_handler.cpp:307–360`, `Admit` | Извлекает IMEI из обычного тега, связывает TCP-сеанс с терминалом и проверяет реестр в registered-only режиме. |
| Durability/БД | `src/storage/durable_telemetry_packet_acceptor.cpp:15–27`; `src/storage/telemetry_spool.cpp:217–230,358–395`; `src/storage/telemetry_storage_record_builder.cpp:100–132` | До ACK выполняет durable staging в файловый spool; отдельный replayer доставляет данные в PostgreSQL. |

## Фактическая бинарная рамка Galileosky

**Подтверждено исходниками.** Для telemetry packet сервер принимает только тип
`0x01` (`PacketType::kData`). Длина и CRC находятся в little-endian:

```text
+---------+-----------------+---------------------------+---------------+
| 0x01    | payload_len LE  | payload, payload_len байт | CRC16-IBM LE  |
+---------+-----------------+---------------------------+---------------+
  1 B             2 B                    N B                   2 B
```

CRC вычисляется `src/protocol/crc16.cpp`: начальное значение `0xFFFF`,
полином `0xA001`, по младшим битам; контрольная сумма покрывает заголовок,
длину и payload, но не два байта CRC. Флаг archive — старший бит поля длины;
для температурного пакета он должен быть равен нулю.

**Подтверждено исходниками.** Обычный IMEI — тег `0x03` с ровно 15 ASCII-цифрами
(`src/protocol/tag_table.cpp`, `ImeiExtractor::IsValid`). Расширенная секция:

```text
FE | extended_length:uint16 LE | (extended_tag_id:uint16 LE | fixed tag payload)*
```

Неизвестный extended tag сервер не может пропустить, поскольку у него нет
универсального поля длины отдельного тега: такой пакет нельзя использовать как
способ расширения контракта без серверной поддержки.

## Расширенные MODBUS-теги

**Подтверждено исходниками.** В
`src/protocol/extended_tag_table.cpp::MakeLowExtendedTagDescriptors`:

| Extended tag ID | MODBUS index в `TelemetryRecord` | Payload |
| --- | ---: | --- |
| `0x0001`…`0x0020` | 0…31 | один signed `int32_t`, little-endian |
| `0x0061`…`0x0080` | 32…63 | один signed `int32_t`, little-endian |

`ModbusValue` (`include/galileo/protocol/modbus_value.h`) определён как
`{ uint8_t index; int32_t raw_value; }`, 4 B, и его публичный масштаб —
`raw_value / 100.0`. Адреса Modbus-регистров, slave-address и function code в
wire-формате отсутствуют. `TagDecoder` читает значение `ReadInt32Le`.

Теги расширенных датчиков температуры `0x0086`…`0x008D` охватывают только
восемь слотов, поэтому они не являются подходящим носителем десяти логических
каналов регистратора.

## Контракт десяти каналов

### Обязательный минимальный вариант (Stage 4C.2)

**Реализовано и host-тестировано.** Соответствие закреплено без сдвигов:

| Пользовательский канал | `logical_index` | Extended tag | MODBUS index |
| ---: | ---: | ---: | ---: |
| 1…10 | 0…9 | `0x0001`…`0x000A` | 0…9 |

Значение пригодного измерения — точная знаковая копия
`temperature_x100` в `int32_t`; повторного масштабирования или округления нет.
Например: −55.00 °C = `-5500` = `84 EA FF FF`, −0.01 °C = `FF FF FF FF`,
0 °C = `00 00 00 00`, 25.50 °C = `F6 09 00 00`, 100.00 °C =
`10 27 00 00`, 125.00 °C = `D4 30 00 00`.

Тег формируется строго при `enabled && bound && valid && fresh`. В текущем
`TelemetrySnapshot` `valid` формируется только для present-канала, поэтому
отдельная проверка `present` в encoder не нужна. Отключённый, непривязанный,
невалидный или stale-канал не получает тега значения. Ноль — обычное корректное
измерение, а не sentinel.
Это представление компактно, но само по себе не показывает причину отсутствия
значения. Сервер уже хранит каждую полученную запись как самостоятельный
`record_json`; он не создаёт автоматически «текущее состояние из десяти
слотов», поэтому UI/нормализатор не должны переносить старое значение вместо
пропущенного тега.

### Расширенный вариант качества

**Предложение, требует серверной поддержки.** Для каждого канала передавать
также tag `0x000B`…`0x0014` (MODBUS indexes 10…19) со статусом:

```text
bits 0..4: enabled, bound, present, valid, fresh
bits 8..15: last_error (значение TlSensorError)
остальные биты: 0, зарезервированы
```

Статусные теги передаются для всех десяти каналов, включая отсутствующие и
disabled. Значение температуры присутствует только при `valid && fresh`.
Так сервер может отличить `0 °C`, stale и отсутствие привязки. Этот вариант
требует новой серверной нормализации регистратора: текущая
`NormalizeRectificationTelemetry` интерпретирует лишь MODBUS 0…6 и ровно пять
каналов RC-F4, поэтому её нельзя применять к регистратору.

`last_measurement_timestamp_ms` — uptime STM32, а не UTC. В минимальный и
расширенный initial-контракт его включать не следует. Если потребуется возраст,
можно позднее зарезервировать MODBUS indexes 20…29 для возраста в ms с чёткой
семантикой saturation; это отдельное решение и серверная схема.

## Идентификация и время

**Подтверждено исходниками.** Первый packet новой TCP-сессии обязан содержать
IMEI; при registered-only режиме IMEI должен находиться в реестре. После
binding IMEI может не повторяться внутри этой же сессии, но после reconnect
потребуется вновь. Несовпадающий повторный IMEI и не зарегистрированный
терминал не принимаются и не подтверждаются.

**Предложение.** В каждом пакете регистратора включать tag `0x03` с одним
постоянным 15-значным IMEI. Это делает packet самодостаточным при reconnect,
ценой 16 B payload. Сам IMEI, процедура регистрации на сервере и место
долговременного хранения в устройстве — **требуют решения**. CFG1 на P0 не
меняется и идентификатор автоматически не назначается.

### DeviceIdentity (Stage 4C.1)

**Подтверждено исходниками и host-тестами.** `App/src/device_identity.c` строит
идентификатор из трёх 32-bit слов заводского UID STM32F446 по адресу
`0x1FFF7A10`: слова идут по возрастанию адреса, каждый сериализуется четырьмя
байтами от младшего к старшему. Над двенадцатью байтами выполняется FNV-1a-64
с offset basis `14695981039346656037` и prime `1099511628211`. Остаток по
`10^14` форматируется с ведущими нулями, затем добавляется 15-я контрольная
цифра Луна.

Алгоритм, порядок байтов и векторы совпадают с RC-F4: UID
`{1,2,3}` даёт `137984906863577`, `{0x12345678,0x9ABCDEF0,0x0BADF00D}` —
`759694294628121`. `00…00` и `FF…FF` признаются недоступным UID. Итог хранится
в RAM в `tl_device_identity_galileosky_id[16]`, читается один раз при
`tl_app_init()` и не требует CFG1 или Flash.

`TL_GALILEOSKY_TERMINAL_ID` — специальный CMake override: пустая строка
означает автоматический UID-ID; непустое значение обязано быть 15 десятичными
цифрами с корректной Луна-цифрой и имеет приоритет. Некорректный override не
подменяется автоматическим. При невозможности получить ID будущая передача
Galileosky должна быть запрещена, но DS18B20, Nextion, CFG1 и RS-485 receiver
остаются независимыми. Ожидаемый ID данного Nucleo `665478817306164` пока
проверен только как валидный override; его аппаратное подтверждение отложено.

Смена MCU закономерно меняет UID-derived ID. Перед первой доставкой новый ID
необходимо проверить на отсутствие дубликата и зарегистрировать на Galileo
Server. Остаётся остаточный риск коллизии: FNV-1a с отображением в 14 цифр не
является криптографической гарантией уникальности.

**Подтверждено исходниками.** Если terminal time отсутствует, storage использует
время приёма как `received_at`; `event_time` появляется лишь при наличии
валидных timestamp-тегов Galileosky. Текущий uptime snapshot нельзя выдавать
за Unix time. **Предложение:** initial Stage 4C не посылает абсолютное время,
серверный timestamp остаётся временем доставки, а момент измерения выражается
quality/fresh. Различение точного времени измерения и доставки требует RTC или
отдельного согласованного server-side контракта.

## ACK и долговечность

**Подтверждено исходниками.** ACK сервера — ровно три байта:
`02 | received_packet_crc16_lo | received_packet_crc16_hi`
(`ConfirmationPacketEncoder::Encode`). TCP-сеанс ставит его в очередь только
после `PacketHandleStatus::kAccepted`.

Для обычной telemetry в durable пути `TelemetryPacketHandler` отдаёт
`kAccepted` только после `AsyncDurableTelemetryPacketAcceptor` получил
`kDurable`. Его writer вызывает `TelemetrySpool::Stage()`: файл записывается,
`flush`/`_commit` выполняются до атомарной публикации в `pending`. Поэтому ACK
подтверждает долговечное попадание в server spool, **но не подтверждает commit
в PostgreSQL**: database delivery выполняется позднее replayer-ом. При ошибке
staging соединение закрывается без ACK. Повреждённый frame, неизвестный тег или
ошибка admission также не дают оснований ожидать ACK.

**Предложение.** Stage 4C формирует packet, но не принимает ACK и не делает
retry. Приём `0x02`, timeout, дедупликация и политика повторов являются границей
Stage 4D. Дубликаты должны быть безопасны server-side: storage строит
детерминированный `ingestion_id` из IMEI, packet payload и индекса записи.

## Размеры и ресурсы

| Вариант | Payload | Полный packet | Оценка передачи по 115200 8N1 |
| --- | ---: | ---: | ---: |
| 1 валидный канал + IMEI | 25 B | 30 B | около 2.6 ms |
| 10 валидных каналов + IMEI | 79 B | 84 B | около 7.3 ms |
| 10 значений + 10 status + IMEI | 139 B | 144 B | около 12.5 ms |

Расчёт использует десять serial-битов на байт и не включает задержки моста.
Все варианты помещаются в существующие TX frame 256 B и далеко меньше Circular
DMA RX 512 B. `TelemetrySnapshot` остаётся copy-out объектом 168 B; кодировщик
не должен увеличивать его или обращаться к модели каналов. Stage 4B normal BIN
занимает 57 864 B при лимите application sectors 0–3 в 65 536 B: до реализации
необходимо измерить итоговый размер, а не обещать запас Flash заранее.

## Проект API кодировщика

**Реализовано.** Чистый host-тестируемый модуль C
`App/include/galileosky_telemetry_encoder.h`, без heap и аппаратных побочных
эффектов:

```c
typedef enum {
  TL_GALILEOSKY_TELEMETRY_OK = 0,
  TL_GALILEOSKY_TELEMETRY_INVALID_ARGUMENT,
  TL_GALILEOSKY_TELEMETRY_INVALID_IMEI,
  TL_GALILEOSKY_TELEMETRY_NO_MEASUREMENTS,
  TL_GALILEOSKY_TELEMETRY_INSUFFICIENT_BUFFER,
  TL_GALILEOSKY_TELEMETRY_ENCODING_ERROR
} TlGalileoskyTelemetryEncodeStatus;

TlGalileoskyTelemetryEncodeStatus tl_galileosky_telemetry_encode(
    const TlTelemetrySnapshot *snapshot,
    const char imei[16],
    uint8_t *output,
    size_t out_capacity,
    size_t *out_size);
```

Кодировщик всегда включает tag `0x03` с переданным явным IMEI и проверяет его
на 15 ASCII-цифр и Луна. Он возвращает `NO_MEASUREMENTS`, не записывая packet,
когда нет пригодных каналов; на любой другой ошибке обнуляет `out_size` и не
изменяет output. Вызывающий сначала получает независимую копию через
`tl_app_telemetry_snapshot_copy()`, затем передаёт готовый packet в транспорт
Stage 4A. Кодировщик не читает DS18B20, `TlChannelModel`, Flash или Nextion и
не управляет MAX3485. Обособленный sender и delivery-service не входят в этот
API.

Формат успешно закодированного minimal packet:

```text
01 | payload_length:uint16 LE | 03 | IMEI[15] | FE |
extended_length:uint16 LE | (logical_index + 1):uint16 LE | temperature_x100:int32 LE | CRC16 LE
```

При одном измерении payload = 25 B, packet = 30 B; при десяти — 79 B и 84 B.
Archive flag не устанавливается. Контрольный vector для IMEI
`000000000000000`, channel 1 = 25.50 °C:

```text
01 19 00 03 30 30 30 30 30 30 30 30 30 30 30 30 30 30 30
FE 06 00 01 00 F6 09 00 00 7F CE
```

CRC над всеми байтами до CRC равен `0xCE7F`; на wire он записан как `7F CE`.
Это двоичное представление имеет размер 30 B и SHA-256
`6DDFD267B4EB19A6230B8F45EFF3A10E8AA40F4A33DF3543AD515D6E108ED021`.

Полный вектор десяти каналов использует IMEI `665478817306164` и значения
`{-5500, -1, 0, 2550, 10000, 12500, -1234, 1, 42, 32767}` в логическом
порядке 0…9. Его двоичные 84 B (они же HEX-представление) таковы:

```text
01 4F 00 03 36 36 35 34 37 38 38 31 37 33 30 36 31 36 34 FE 3C 00
01 00 84 EA FF FF 02 00 FF FF FF FF 03 00 00 00 00 00 04 00 F6 09
00 00 05 00 10 27 00 00 06 00 D4 30 00 00 07 00 2E FB FF FF 08 00
01 00 00 00 09 00 2A 00 00 00 0A 00 FF 7F 00 00 44 8B
```

CRC над байтами до CRC равен `0x8B44`, на wire — `44 8B`; SHA-256 полного
бинарного вектора —
`3A72C9ADF7387EBEE08C5453AD90AFED582F9DFA2A6D7F66122001D81214101A`.
Оба эталонных бинарных представления закреплены как byte-массивы в
`tests/host/galileosky_telemetry_encoder_test.c` и могут быть использованы
серверным decoder test на Stage 4C.3 без повторного кодирования.

## План тестов Stage 4C

1. Host golden vectors: один, десять и ноль валидных каналов; disabled,
   unbound, missing, invalid и stale; −55.00, −0.01, 0, 25.50, 100 и 125 °C.
2. Проверить tag/index 1:1, signed little-endian payload, payload length и
   CRC16. Контрольный минимальный frame для IMEI `000000000000000` и 25.50 °C
   в channel 1 до CRC:
   `01 19 00 03 30 30 30 30 30 30 30 30 30 30 30 30 30 30 30 FE 06 00 01 00 F6 09 00 00`;
   CRC = `CE7F`, на wire добавляются `7F CE`.
3. Проверить ровно недостаточный output buffer, NULL/нецифровой IMEI,
   повторное кодирование snapshot и отсутствие переполнения счётчиков/размера.
4. Добавить независимый серверный decoder test: packet encoder должен
   декодироваться в MODBUS indexes 0…9 с ожидаемыми raw values; unknown tags
   и неверный CRC должны отвергаться.
5. Для расширенного варианта добавить server normalizer tests: каждое
   сочетание quality flags, отсутствие value при non-valid, отсутствие
   переноса старого значения и JSON/API contract.
6. После unit-тестов — интеграция через реальный прозрачный мост. ACK/retry
   тесты остаются для Stage 4D.

## Влияние на сервер и PostgreSQL

**Подтверждено исходниками.** Raw MODBUS values уже сериализуются в
`record_json` и доступны через обычную telemetry history. В storage также
имеется специализированная нормализация ректификации, но она требует все
indexes 0…6, `current_archive_record_number` и RC-F4-специфичные флаги; она
не является моделью регистратора.

**Предложение.** До выпуска расширенного контракта создать на сервере отдельную
нормализацию `temperature_logger`, 10-channel JSON/API model и, при
необходимости, самостоятельную PostgreSQL-проекцию истории. Миграция не нужна
для приёма/сохранения raw packet, но нужна для типизированного UI, качества и
гарантированного отображения пустых каналов. Решение о новой таблице либо
JSON-only представлении — **требует решения владельца Galileo Server**.

## Открытые решения и рекомендуемые подэтапы

1. **Требует решения:** постоянный 15-значный IMEI, владелец и место его
   хранения; регистрация этого IMEI на Galileo Server.
2. **Требует решения:** minimal-only contract или расширенные десять status
   tags; для production UI рекомендован расширенный вариант.
3. **Требует решения:** нужна ли абсолютная временная метка/RTC и отдельный
   возраст измерения.
4. **Требует решения:** типизированная PostgreSQL-модель и API регистратора.

Рекомендуемое разбиение:

- **4C.1:** согласовать IMEI, quality contract и серверный normalizer/API;
  server-side fixture tests без STM32.
- **4C.2:** реализовать и host-тестировать чистый STM32 encoder с выбранным
  минимальным или расширенным контрактом; контролировать Flash/RAM.
- **4C.3:** серверная нормализация, PostgreSQL/API и совместные decoder tests.
- **4C.4:** безопасная интеграция encoder с транспортом Stage 4A и сквозное
  испытание через USR-DR164/Galileo Server.
- **4D:** только после этого приём ACK, timeout/retry, очередь доставки и
  диагностика подтверждений.
- **4E:** отображение на Nextion `UNKNOWN/WAITING`, `CONFIRMED` и
  `NO_CONFIRMATION` по данным STM32, а не по наличию TCP-соединения.

## Stage 4C.4-A — аудит сохранения температур на Galileo Server

Аудит выполнен по исходникам Galileo Server revision
`f9e9c93f2440c2ac95c4dd292e08f448676782a2`. Production-код сервера,
миграции PostgreSQL, рабочие TCP-сеансы и база данных не изменялись и не
открывались. Ниже «подтверждено» означает либо прямое прохождение исходников,
либо изолированный unit-тест без подключения к PostgreSQL и сети.

### Подтверждённый путь данных

```text
packet Galileosky
  -> PacketParser / TelemetryParser
  -> TelemetryBuilder / TelemetryRecord.modbus_values[0..63]
  -> TelemetryRecordJsonSerializer
  -> PersistedTelemetryRecord.record_json
  -> TelemetrySpool (pending, restart/replay)
  -> PostgreSQL telemetry_records.record_json JSONB
  -> PostgreSQLTelemetryHistorySource
  -> GET /api/v1/terminals/{imei}/telemetry (обычный JSON)
```

1. `src/protocol/tag_decoder.cpp:1310-1318` читает расширенный MODBUS tag как
   signed `int32` little-endian вместе с semantic index. В
   `src/protocol/telemetry_builder.cpp:310-313` значение помещается в
   `TelemetryRecord::modbus_values[index]`. Модель содержит 64 optional-slot,
   поэтому indexes 0…9 не имеют отдельного лимита либо взаимного преобразования.
2. `src/storage/telemetry_record_json_serializer.cpp:1199-1214` записывает
   только присутствующие slots в JSON-массив `modbus_values` с полями `index`,
   `raw_value` и scale-derived `value`. Нулевое значение остаётся значением, а
   не превращается в отсутствие; отсутствующий канал вовсе не материализуется.
3. `TelemetryStorageRecordBuilder::Build()` сохраняет тот же JSON в
   `PersistedTelemetryRecord` (`src/storage/telemetry_storage_record_builder.cpp:105-142`).
   `TelemetrySpool` пишет и восстанавливает `record_json` как строку
   (`src/storage/telemetry_spool.cpp:99-111,164-182`), не нормализуя MODBUS
   fields. Replayer передаёт этот durable record в database sink.
4. Базовая migration создаёт `telemetry_records.record_json JSONB NOT NULL`
   (`db/migrations/001_initial.sql:37-74`). Вставка общего telemetry record
   выполняется `PostgresqlTelemetryBatchStore`
   (`src/storage/postgresql_telemetry_batch_store.cpp:46-63,217-229`); отдельная
   таблица или migration для десяти температур не требуется.
5. `PostgresqlTelemetryHistorySource` выбирает JSON-массив без потери
   (`src/storage/postgresql_telemetry_history_source.cpp:46-47,92-93,130-131,
   315-316`). Обычный history serializer возвращает его как `modbus_values`
   (`src/admin/json_serializer.cpp:711-718`).

Итог: packet регистратора с MODBUS indexes 0…9 и температурой `int32 x100`
проходит generic server pipeline без RC-F4 normalizer и без преобразования
знака, порядка или отсутствующих каналов.

### Изолированные проверки

В runtime-сборке Galileo Server выполнен только следующий фильтр unit-тестов:

```text
TelemetrySpoolTest.StageLoadAndRestartPreserveBatch
JsonSerializerTest.*ScopeSensor*
```

Пройдены 5 из 5 тестов. Они подтверждают, соответственно, сохранение batch при
`Stage -> Load -> restart -> Load` и JSON-контракт MODBUS для отрицательных,
нулевых, граничных и отсутствующих значений; compact-v1 намеренно остаётся
байт-в-байт без MODBUS fields. Эти тесты не подключались к PostgreSQL, не
производили TCP-приём и не трогали production spool.

Отдельный Stage 4C.3 decoder harness ранее подтвердил именно encoder vector
регистратора: IMEI `665478817306164`, десять signed raw values
`{-5500,-1,0,2550,10000,12500,-1234,1,42,32767}` и корректные CRC. Попытка
объединить этот ручной harness с server storage classes в локальном артефакте
завершилась аварийно из-за несовместимости локальной линковки test executable;
она не использовалась как доказательство и не меняла сервер. Поэтому
сквозной packet→spool test с ровно этим vector остаётся желательной
дополнительной проверкой, но не является препятствием для вывода по
существующему serializer/spool коду и штатным unit-тестам.

### REST, latest и WebSocket

**History REST готова для raw данных.** `RequestRouter` обслуживает
`GET /api/v1/terminals/{imei}/telemetry`; обычный JSON включает
`modbus_values`. При отсутствии device time следует использовать режим
сортировки/интервала `received_at`: `event_time` заполняется только когда
`TelemetryRecord::BestAvailableTime()` нашёл валидный timestamp
(`telemetry_record.h:155-166`, `telemetry_storage_record_builder.cpp:109-112`).
Для initial packet без UTC это нормальная и достаточная серверная временная
метка доставки.

**Ограничение compact history.** Ветка `format=compact` вызывает
`SerializeTelemetryHistoryCompact()` (`src/admin/request_router.cpp:862`), а
`src/admin/json_serializer.cpp:838` не содержит `modbus_values`. Такой формат
нельзя использовать для отображения температур регистратора.

**Ограничение Latest/WS.** `LatestTelemetryRecordSink` строит generic snapshot,
но специализированная `NormalizeRectificationTelemetry` требует RC-F4 набор
indexes 0…6, archive number и флаги. Текущий `LatestTelemetryObject`
(`src/admin/json_serializer.cpp:230-323,688`) и WebSocket
`/ws/v1/telemetry` (`src/admin/admin_session.cpp:75`) не публикуют общий массив
`modbus_values`. Следовательно, сервер уже способен надёжно принять и хранить
данные регистратора, но live/Latest UI десять температур пока не предоставляет.

### Admission и регистрация

Для первой сессии `TelemetryPacketHandler::Admit()` требует валидный IMEI. При
`TerminalAdmissionPolicy::kRegisteredOnly` не найденный в
`RegisteredTerminalRegistry` IMEI отклоняется до durable staging и ACK
(`src/application/telemetry_packet_handler.cpp:307-355`); также registry
проверяется на каждом packet уже bound session. Политика `kAllowAll` существует,
но не должна использоваться как замена регистрации production-устройства.

Перед первым сквозным испытанием IMEI устройства `665478817306164` требуется
зарегистрировать штатным server-side способом в `public.devices` с
`is_registered=TRUE`. Регистрационный сервис использует именно этот контракт
(`src/application/postgresql_terminal_registration_service.cpp:54-65`).

### Решение по результату аудита

Принят вариант **B — приём и долговечное generic-хранение без потери доступны
уже сейчас; специализированное представление температуры в Latest/WebSocket
потребует отдельного server-side этапа.**

Это означает для следующих работ:

- Stage 4C.4-B может интегрировать encoder с transport и проверять delivery/
  server ACK после регистрации IMEI, не меняя PostgreSQL schema и не добавляя
  RC-F4 normalizer.
- В проверках истории использовать обычный JSON endpoint, не `format=compact`.
- Отдельный server этап необходим перед live dashboard/REST latest для
  регистрации: явный 10-channel temperature DTO, names/quality/absence и
  WebSocket/Latest serialization. Он не блокирует саму передачу и сохранение.
- Stage 4E может отображать delivery status только по protocol ACK, а не по
  наличию TCP либо Latest UI.

## UTC time model for temperature measurements (Stage 4C.4-T0)

### Установленные факты

Текущая Firmware не имеет работающего RTC-контура. В
`temperature-logger.ioc` среди IP присутствуют только RCC, TIM2 и USART; RTC,
LSE и LSI не сконфигурированы. `Src/main.c` инициализирует GPIO, USART1, DMA,
USART6 и TIM2, но не вызывает `MX_RTC_Init()`. В
`Inc/stm32f4xx_hal_conf.h` отключён `HAL_RTC_MODULE_ENABLED`. Системные часы
работают от HSE bypass 8 MHz через PLL на 180 MHz; TIM2 тактируется от APB1 и
даёт 32-bit микросекундный счётчик 1 MHz. `HAL_GetTick()` является отдельной
монотонной шкалой миллисекунд и переполняется примерно через 49,7 суток.

Следовательно, `measurement_timestamp_ms`, `captured_at_ms`, TIM2 и все
текущие диагностические timestamps не являются UTC и не могут быть отправлены
в tag `0x20`.

Исходники STM32F446 HAL содержат `BKP0R…BKP19R` (20 32-bit backup-регистров),
но текущая Firmware RTC/backup domain не читает и не записывает: все они
свободны **только с точки зрения данного firmware**. Факт наличия LSE-кварца,
разводки PC14/PC15, питания VBAT и батареи на фактической Nucleo/стенде не
установлен исходниками и не должен предполагаться. Также не доказана
пригодность LSI по точности или сохранению времени после полного отключения.

На HMI есть собственные поля Nextion `rtc0…rtc5` и страница clock, однако в
Firmware отсутствуют команды `RTC,SET`, `SETTIME` либо иной приём даты/времени
по USART1. Поэтому отображаемые сейчас дата и время принадлежат панели и не
синхронизированы с STM32; это не источник UTC для измерений.

### Результат аудита RC-F4

Для повторного использования пригодна **модель доверия**, а не готовая
CubeMX-конфигурация RC-F4:

- `RtcTrust` хранит marker, время последней установки и CRC32 в трёх backup
  регистрах; marker записывается последним. Оборванный `RTC,SET` поэтому не
  превращает случайное календарное значение в доверенное.
- После старта валидные backup metadata и календарь дают состояние
  `VERIFYING`; доверие появляется только после продвижения секунд в окне
  1,2…2,2 s. Host-тесты RC-F4 покрывают первое включение, повреждённые marker/
  CRC, переход полуночи, wrap `HAL_GetTick`, не движущиеся часы и ошибочный
  календарь.
- RC-F4 использует LSE, `BKP0R…BKP2R` и seconds-since-2000. Эти конкретные
  настройки нельзя переносить до аппаратной проверки регистратора. Для
  регистратора предпочтительнее публично оперировать Unix UTC seconds, а
  внутреннее calendar conversion изолировать внутри RTC service.

### Рекомендуемая реализация

Основной вариант — аппаратный RTC STM32 с **подтверждённым LSE** и, если
необходимо переживать полное отключение питания, с подтверждённым питанием
VBAT. Время один раз устанавливается оператором через отдельный сервисный
интерфейс `UTC,SET` с полным UTC значением; источник команды может быть HMI
либо сервисный RS-485/USB, но после установки измерения и отсчёт RTC полностью
независимы от HMI, сети и Galileo Server. CFG1 не содержит время и не меняется.

До аппаратного подтверждения LSE/VBAT допустим только режим «UTC
неподтверждено»: DS18B20, Nextion, snapshot и RS-485 продолжают работать, но
production packet Galileosky не формируется. Если LSE отсутствует, решение о
LSI с измеренной калибровкой либо о внешнем RTC — отдельное hardware-решение;
LSI не следует автоматически объявлять эквивалентом LSE. Wi-Fi, USR-DR164 и
server ACK не являются источником времени: текущий протокол ответа сервера
UTC не передаёт.

| Вариант | Автономность | После полного отключения | Ограничение |
| --- | --- | --- | --- |
| STM32 RTC + LSE + VBAT + `UTC,SET` | Да | Да, только после проверки VBAT | Рекомендуемый вариант |
| STM32 RTC + LSE без VBAT | Да | Нет; повторная установка после потери питания | Допустим для стенда |
| LSI RTC | Да | Не доказано; требуется измерить дрейф | Не принимать без отдельного решения |
| Время от HMI | Нет для первичной установки, далее да | Зависит от RTC STM32 | HMI сейчас не имеет протокола установки |
| Внешняя сеть/сервер | Нет до появления отдельного контракта | Нет гарантии | Не реализовано |

### Trust и привязка monotonic к UTC

Новый hardware-neutral `TlRtcTrust` следует строить по RC-F4 с тремя
зарезервированными регистрами `BKP0R…BKP2R`: format/commit marker, Unix seconds
успешной установки и CRC32. При `UTC,SET` порядок обязан быть таким: снять
marker, установить RTC, прочитать и проверить календарь, записать seconds и
CRC с read-back, затем записать marker. На boot доверие отсутствует, пока
календарь невалиден, backup CRC/marker неверен, время меньше записанного либо
секунды не продвинулись за verification window.

`TlUtcAnchor` не заменяет RTC, а делает безопасное преобразование timestamp
измерения:

```text
anchor = { trusted, utc_seconds, monotonic_ms, sync_generation }
elapsed_ms = uint32(measurement_ms - anchor.monotonic_ms)
measurement_utc = anchor.utc_seconds + floor(elapsed_ms / 1000)
```

Якорь обновляется из проверенного RTC не реже одного раза в секунду и всегда
после подтверждённого `UTC,SET`. Unsigned-разность допускает один wrap
`uint32_t`; периодическое обновление anchor делает возраст измерения в
несколько секунд однозначным и не допускает переполнения. Перед выдачей UTC
проверяется диапазон `2020-01-01T00:00:00Z … 2099-12-31T23:59:59Z`: верхняя
граница соответствует двухразрядному году STM32 RTC и остаётся внутри
`uint32` tag `0x20`.

Неожиданный calendar read failure, обратный ход RTC, выход из диапазона или
несанкционированный скачок времени немедленно отменяют trust. Явный `UTC,SET`
тоже создаёт новую `sync_generation`; до следующего verification нельзя
отправлять измерения, сделанные до этой генерации. Так предотвращается выдача
старого измерения с новой либо будущей датой. Локального журнала измерений
пока нет, поэтому измерения без доверенного UTC не могут быть обещаны к
доставке позднее.

### Семантика времени измерений

Сервис DS18B20 выполняет broadcast `SKIP_ROM + CONVERT_T`, ждёт 750 ms, затем
читает scratchpad каждого присутствующего датчика последовательно. Все датчики
одного успешного broadcast conversion физически измеряют температуру в общем
интервале conversion; корректная общая точка пакета — его завершение
`conversion_ready_ms`, а не момент последующего snapshot capture или сетевой
доставки. Tag `0x20` несёт UTC этой точки с точностью до секунды.

Существующее поле `measurement_timestamp_ms` фиксирует момент успешного
последовательного чтения конкретного ROM, а snapshot раз в 250 ms сохраняет
также last-known-good значение, пока оно fresh. При ошибке одного датчика
packet поэтому потенциально смешивает текущий и предыдущий циклы. Исходники
не задают строгой верхней границы между первым и последним чтением: за poll
выполняется один ROM, а задержки main-loop могут меняться. Нельзя выдавать
общий UTC tag для такого смешанного набора как точное время каждого значения.

Перед интеграцией требуется минимальное внутреннее расширение: `cycle_id` и
`cycle_reference_ms` должны появиться у каждого успешно прочитанного значения
и в `TlTelemetryChannel` (либо в эквивалентном immutable companion metadata).
Транспорт выбирает только каналы одной текущей `cycle_id`; retained fresh
значения другого цикла исключаются. При отсутствии хотя бы одного допустимого
канала данного цикла production packet не создаётся. Это сохраняет
`TelemetrySnapshot` как copy-out модель десяти каналов и не меняет Galileosky
wire-format; потребуется лишь поднять внутреннюю snapshot version и обновить
host-тесты.

### Encoder и серверный контракт

Будущий encoder не читает RTC/HAL и получает проверенную метку явным
аргументом:

```c
typedef struct {
    uint32_t unix_seconds;
    uint32_t cycle_id;
    bool trusted;
} TlTelemetryMeasurementTime;

TlGalileoskyTelemetryEncodeStatus tl_galileosky_telemetry_encode(
    const TlTelemetrySnapshot *snapshot,
    const TlTelemetryMeasurementTime *measurement_time,
    const char imei[16], uint8_t *output, size_t out_capacity,
    size_t *out_size);
```

Encoder обязан отвергать `trusted=false`, нулевой/вне диапазона UTC и
несогласованную `cycle_id`; он пишет tag `0x20 | unix_seconds:uint32 LE` после
IMEI и до `0xFE`, затем заново вычисляет payload length и CRC16. `0x21` пока
не включается. Размеры подтверждаются форматом: один канал — 35 B, десять
каналов — 89 B, то есть на 5 B больше прежних 30/84 B. Старые golden vectors
сохраняются для режима без time tag; новые production vectors должны проверить
tag `0x20`, unsigned LE, CRC, минимальную и максимальную допустимые даты.

Galileo Server revision `f9e9c93f2440c2ac95c4dd292e08f448676782a2` уже
описывает `0x20` как fixed 4 B `uint32 LE Timestamp` и `0x21` как optional
fixed 2 B milliseconds (`src/protocol/tag_table.cpp:127-138`).
`TelemetryRecord::BestAvailableTime()` принимает `0x20` без `0x21` с секундной
точностью, а storage записывает его в `event_time`, сохраняя независимый
server `received_at` (`telemetry_record.h:155-166`,
`telemetry_storage_record_builder.cpp:109-112`). Изменения Galileo Server и
PostgreSQL для этого не нужны.

### Ресурсы, тесты и hardware-план

Текущий Stage 4C.2 link-smoke занимает 59 936 B при лимите application
sectors 0–3 в 65 536 B: запас около 5 600 B. RTC service, trust state,
calendar conversion, HAL RTC и backup adapter могут заметно сократить этот
запас; точная цена пока не измерена и не должна подменяться оценкой. Перед
принятием реализации нужен отдельный ARM link-smoke. Для снижения риска надо
сначала реализовать чистые host-модули trust/anchor/calendar, а затем сравнить
вариант HAL RTC и минимальный register-level adapter без автоматического
размещения приложения в sector 4.

Обязательные host-тесты: UTC в пределах и за пределами диапазона; `trusted`
false; Luhn/encoder прежних vectors; tag `0x20` и CRC; wrap monotonic;
полночь, leap year и 2099/2100 boundary; reverse/set RTC; interrupted backup
transaction; новый `sync_generation`; current/previous cycle; отсутствующий
ROM; и задержанная доставка с сохранением исходного event time.

До прошивки отдельная hardware-приёмка должна проверить: конкретную ревизию
Nucleo и её схему, наличие и запуск LSE, PC14/PC15, отсутствие конфликта с
платой, VBAT и backup retention при VDD-off, cold boot без VBAT, software
reset, точность/дрейф, чтение календаря и корректное запрещение production
packet до trust. Ни Flash, ни CFG1, ни HMI в рамках Stage 4C.4-T0 не менялись.

## Чистое ядро RTC и metadata циклов (Stage 4C.4-T1)

T1 не включает RTC в CubeMX, не меняет `.ioc`, `app.c`, текущий цикл DS18B20
или формат `TlTelemetrySnapshot`. Его назначение — дать будущему HAL-адаптеру
и encoder проверяемые, не зависящие от периферии правила.

### Единая монотонная шкала

`measurement_timestamp_ms`, `TlChannelMeasurement` и `TlTelemetrySnapshot`
уже используют `HAL_GetTick()` в миллисекундах. Именно эта 32-битная шкала
выбрана для cycle metadata и UTC anchor. TIM2 — независимый счётчик
микросекунд для 1-Wire, RS-485 и диагностики; смешивать его с timestamp
измерений нельзя. Разность `HAL_GetTick()` всегда вычисляется как unsigned
`uint32_t`, поэтому один wrap корректен. Anchor ограничивает возраст lookup
семью днями и должен обновляться существенно чаще 49,7 суток.

### `RtcTrustCore`

`rtc_trust_core.h/.c` принимает только значения, предоставленные будущим
адаптером: готовность clock source, валидность календаря, UTC seconds и
монотонный timestamp. HAL и backup-регистры из него не вызываются.

Состояния: `UNINITIALIZED`, `UNTRUSTED`, `VERIFYING`, `TRUSTED`, `FAULT`.
После валидного metadata core ждёт не менее 1200 ms реального продвижения RTC;
marker и правдоподобная дата сами по себе не дают `TRUSTED`. Отсутствие
продвижения до 2200 ms возвращает `UNTRUSTED`; invalid calendar, обратный ход
либо скачок, несовместимый с elapsed monotonic time, переводит уже начатую
проверку или доверенный clock в `FAULT`.

Допустимый интервал `uint32_t` UTC: `2020-01-01T00:00:00Z` …
`2099-12-31T23:59:59Z`. Это исключает фиктивные даты, укладывается в tag
`0x20` и соответствует двухразрядному году STM32 RTC. Программная проверка
не доказывает работоспособность LSE: LSE, PC14/PC15, VBAT и retention остаются
предметом T2 hardware-приёмки.

### Контракт BKP0R…BKP2R

Три регистра достаточны для малого commit-record:

| Регистр | Значение |
| --- | --- |
| BKP0R | `0x544C5401` — marker и версия формата 1 |
| BKP1R | Unix UTC seconds последнего явного set |
| BKP2R | CRC32 little-endian слов `marker`, `set_unix_seconds`, domain constant |

Будущий HAL writer сначала записывает BKP0R=0, затем BKP1R, BKP2R и marker в
BKP0R последним. Поэтому прерванная операция не даёт валидной commit-записи.
При boot marker, CRC, диапазон UTC, clock/calendar и условие
`observed_utc >= set_utc` обязательны, но всё равно запускают только
`VERIFYING`. Недостаток трёх слов не обнаружен: все данные trust — текущий
RTC и кратковременные наблюдения — не обязаны переживать Reset.

### `UtcAnchor`

`utc_anchor.h/.c` хранит `{ unix_seconds, monotonic_ms, generation,
trusted }`. `tl_utc_anchor_update()` принимает anchor только от trusted RTC и
увеличивает generation (ноль резервируется как отсутствие anchor). Lookup
`tl_utc_anchor_to_unix_seconds()` выполняется для **времени измерения**, не
для времени encoder; не доверенное время, дистанция больше семи дней и выход
из representable range отвергаются. Обратные lookup до anchor поддерживаются
с округлением к предыдущей секунде. HAL-адаптер будущего этапа должен брать
anchor на границе секунды RTC: seconds-only API не притворяется источником
неизвестной миллисекундной фазы.

Повторная синхронизация, в том числе с UTC назад, создаёт новую generation.
Интеграция не вправе датировать новым anchor значения, полученные до него.
Публичный `TlTelemetryMeasurementTime { unix_seconds, cycle_id, trusted }`
уже фиксирует будущий вход encoder; T1 не добавляет tag `0x20` в пакет.

### `MeasurementCycle`

`measurement_cycle.h/.c` — чистая машина
`IDLE → CONVERTING → READING → IDLE`. Начало каждого успешного broadcast
`CONVERT_T` выделяет новый `cycle_id` (1…`UINT32_MAX`, wrap в 1) и фиксирует
`cycle_reference_ms`. Только после conversion complete, отдельных результатов
чтения и `finish()` metadata становится ready. Ошибка одного ROM записывает
его как непригодный результат текущего цикла, не уничтожая результаты других
ROM. Новый conversion до finish отклоняется; аудит существующего драйвера
подтвердил, что он сам запускает `CONVERT_T` лишь из `IDLE`, после завершения
последовательных чтений.

Будущий producer сохраняет для каждого logical channel `{cycle_id,
measured_ok}` рядом со snapshot. Передача допускает исключительно
`enabled && bound && valid && fresh` **и** совпадение с ready выбранным
cycle_id. Поэтому retained/fresh значение канала 2 из N-1 не попадёт в пакет
цикла N, если чтение канала 2 в N неудачно. Если совпадающих каналов нет,
production packet не формируется.

T1 намеренно не меняет подтверждённые размеры `TlTelemetrySnapshot` (168 B)
и `TlTelemetrySnapshotStore` (176 B). Рекомендуемая интеграция T2/T3 —
отдельный companion store metadata, обновляемый вместе с immutable copy-out
snapshot; так не меняется ABI HMI и уменьшается риск рассинхронизации.

### API, vectors и ресурсы

Новые host-тесты покрывают marker/CRC, неподвижный и движущийся RTC, reverse
и jump, reset/wrap monotonic; прямой и обратный UTC lookup, границу секунды,
устаревший anchor и повторную sync; один, частичный, ошибочный и
переполненный DS18B20 cycle. Golden constants: marker `0x544C5401`, CRC32
domain `0xC1A0A401`, verify 1200/2200 ms, anchor maximum 604800000 ms.

Модули добавлены в `tl_model`, но обычная прошивка не вызывает их, поэтому
linker GC не увеличивает штатный образ. `TL_TIME_MODEL_LINK_SMOKE=ON` добавляет
отдельный ARM-only consumer `tests/arm/time_model_link_smoke.c`. Он использует
DeviceIdentity, encoder Galileosky, `RtcTrustCore`, `UtcAnchor`,
`MeasurementCycle` и copy-out `TelemetrySnapshotStore`, но не вызывается из
производственного кода и не создаёт глобального состояния. Это не production
path и не включает HAL RTC. Добавление RTC HAL, calendar conversion и backup
adapter будет измерено отдельно до изменения flash layout.

### Программная приёмка T1-R1

25.11.2026 выполнены последовательные сборки существующими каталогами
`MinGW Makefiles` (по одному заданию). Обычный и диагностический host CTest
завершились успешно: **22/22** тестов в каждом варианте (5,72 s и 7,53 s
соответственно). В их составе прошли все прежние тесты моделей/протоколов,
а также `rtc_trust_core`, `utc_anchor` и `measurement_cycle`.

| Образ | Flash (`text+data`), Б | RAM (`data+bss`), Б | BIN, Б | SHA-256 BIN |
| --- | ---: | ---: | ---: | --- |
| Обычный ARM | 58 976 | 10 248 | 58 988 | `F67B72E5F8BF677FCD5CC4D0945AA72CC04C811ABBC2DBDED973B15A7D1E77D5` |
| Диагностический ARM | 69 764 | 10 984 | 69 776 | `C9C305F2264DE2D922B471C9738922B49467E409CC778FD551E14FAEC627F473` |
| Полный ARM link-smoke | 61 860 | 10 248 | 61 872 | `147BA1498459E701741858941BDA1EFFE972D3895ACEC11558D63DCEE61D019B` |

Значения Flash/RAM в таблице получены как `text+data` и `data+bss` из
`arm-none-eabi-size`; строка raw `size` обычного образа —
`58848/128/10120`, диагностического — `69636/128/10856`, link-smoke —
`61732/128/10120`. Обычный BIN оканчивается на `0x0800E66B` и остаётся в
секторах 0–3. Диагностический BIN оканчивается на `0x0801108F`, то есть
заходит в sector 4 и является только программным диагностическим образом,
не кандидатом на обычную установку с процедурой sectors 0–3.

Полный link-smoke с `TL_TIME_MODEL_LINK_SMOKE=ON` успешно скомпоновал
тестовый consumer. В map присутствуют `tl_time_model_link_smoke`,
`tl_device_identity_build_galileosky_id`,
`tl_galileosky_telemetry_encode`, `tl_rtc_trust_init`,
`tl_utc_anchor_update`, `tl_measurement_cycle_begin_conversion` и
`tl_telemetry_snapshot_store_copy`. Все три ARM link прошли встроенную
проверку карты: приложение имеет границу ниже `0x08040000`, а sectors 6–7
остаются зарезервированными для CFG1 (`0x08040000…0x0807FFFF`).

Ninja-путь не использован как приёмочный: с CMake 4.2.3 из
`C:\\Program Files\\CMake` и Ninja 1.13.2 его последовательная сборка
останавливалась уже после первого объектного файла. Dry-run показал
сгенерированную команду static archive через `cmd.exe /C` с вложенным
неэкранированным путём `C:\\Program Files\\CMake\\bin\\cmake.exe`.
Это воспроизводимое условие генератора/command wrapper, а не ошибка исходников
или ARM compiler: те же источники и toolchain полностью собраны `MinGW
Makefiles`. Доступ к дереву процессов в среде диагностики был запрещён, поэтому
точная внутренняя причина `cmd.exe` не объявляется доказанной. `CMakePresets`
в T1-R1 не менялся; временный обход — уже существующие рабочие каталоги
`MinGW Makefiles` с `--parallel 1`.

## Безопасный RTC adapter и сервисная установка UTC (Stage 4C.4-T3-A)

T3-A добавляет программный фундамент, но намеренно **не подключает** его к
`tl_app_init()`, `tl_app_poll()`, DS18B20, `TelemetrySnapshot`, USART1 или
HMI. На Nucleo остаётся Stage 4B Firmware; этот этап не выполнял Reset,
операции Flash, GDB или запись в RTC/backup domain реального контроллера.

### Граница API

`rtc_adapter.h/.c` содержит переносимую политику и таблицу операций
`TlRtcAdapterOps`; fake реализует её в host-тесте, а единственный код с HAL и
регистрами находится в `rtc_stm32.c`. Публичные операции:

- `tl_rtc_adapter_initialize()` — только аудит/разрешённая начальная
  настройка clock domain;
- `tl_rtc_adapter_read_calendar()` — читает RTC строго в порядке Time, Date,
  валидирует календарь и переводит его в Unix UTC;
- `tl_rtc_adapter_read_metadata()` — читает BKP0R…BKP2R и проверяет marker,
  диапазон и CRC;
- `tl_rtc_adapter_set_utc()` — требует явный `authorized=true`, записывает
  UTC-календарь и создаёт metadata commit;
- `tl_rtc_adapter_get_diagnostics()` — снимает состояние без записи.

`rtc_stm32.c` включает доступ к backup domain через PWR/DBP и ждёт DBP не
более 100 ms. Для пустого domain он включает LSE и ждёт `LSERDY` не более
5000 ms. Ни `BDRST`, ни `HAL_RTC_DeInit()`, ни
`HAL_RCCEx_PeriphCLKConfig()` не используются: последний HAL helper может
сбросить уже существующий backup domain при смене `RTCSEL`.

### Проверенная таблица `RCC_BDCR`

| Состояние при чтении | Политика adapter | Запись в BDCR |
| --- | --- | --- |
| `RTCSEL=LSE`, `LSERDY=1`, `RTCEN=1` | использовать текущий RTC | нет |
| `RTCSEL=0` | разрешить первоначальную LSE-конфигурацию без `BDRST` | только LSEON, RTCSEL=LSE, RTCEN после `LSERDY` |
| `RTCSEL=LSI` или HSE | `CLOCK_SOURCE_CONFLICT` | нет |
| `RTCSEL=LSE`, `LSERDY=0` | `LSE_NOT_READY` | нет |
| `RTCSEL=LSE`, `RTCEN=0` | `RTC_DISABLED` | нет |
| другое/ошибка чтения | отказ | нет |

Таким образом adapter не переключает выбранный source и не пытается
«восстановить» отключённый RTC без отдельной доказанной политики.

### Календарь, metadata и старое RC-F4 состояние

Календарь принимается только в UTC диапазона
`2020-01-01T00:00:00Z…2099-12-31T23:59:59Z`; проверяются месяц, день,
високосность, часы/минуты/секунды и граница 2099/2100. Валидная дата сама не
делает время trusted: далее работает `RtcTrustCore` из T1.

Формат BKP не изменён:

| Регистр | Контракт |
| --- | --- |
| BKP0R | `0x544C5401` — marker/version |
| BKP1R | Unix UTC seconds последней сервисной установки |
| BKP2R | CRC32 marker, seconds и domain constant `0xC1A0A401` |

Обычная инициализация только читает эти слова. Поэтому оставшиеся от RC-F4
локальный календарь и marker `0x52544301` не трактуются как UTC и не
переписываются: результат — `UNTRUSTED`, без очистки backup domain.

Сервисная запись делает commit в порядке: авторизация и диапазон → BKP0R=0 →
RTC calendar UTC → Time/Date read-back (допуск 2 s) → BKP1R → BKP2R с
read-back → BKP0R marker последним с read-back → `RtcTrustCore=VERIFYING`.
Ошибки calendar/write/readback оставляют marker невалидным. После фактической
потери питания между отдельными регистрами нельзя программно гарантировать
состояние уже совершившейся аппаратной записи, но marker-last не позволяет
частичной обычной последовательности выглядеть commit-записью.

### Сервисный протокол — ещё не USART1 runtime

`utc_service.h/.c` — чистый парсер, допускающий ровно полные ASCII строки:

```text
UTC,ARM
UTC,SET,<unix-seconds>,<nonce>
```

`ARM` выдаёт ненулевой одноразовый nonce на 30 s. Любая полная `SET`-попытка
после активного ARM потребляет разрешение — в том числе при неверном nonce,
timestamp или синтаксисе. Возвращаются статусы `ARMED`, `SET_AUTHORIZED`,
`EXPIRED`, `NOT_ARMED`, `NONCE_MISMATCH`, `TIMESTAMP_INVALID` и
`SYNTAX_ERROR`. Nonce защищает от случайного повторного ввода, но не является
криптографической аутентификацией.

Привязки к UART пока нет. Для T3-B требуется маршрутизатор complete line,
который до передачи в сервис строго классифицирует фрейм, начинающийся с
`UTC,`, после отделения кадров действующего Nextion протокола. Размер команды
ограничен 47 символами, что меньше существующей ёмкости Nextion frame 96 B;
фрагмент или обычный HMI-кадр не может сам стать `UTC,SET`. USART6 для этого
не используется.

### Программная приёмка и расход памяти

25.11.2026 новые host fake/test покрыли таблицу BDCR, старый RC-F4 marker,
повреждённый CRC, LSE ready/not-ready, `RTCSEL=0/LSI/HSE`, отключённый RTC,
отказ без разрешения, неверный UTC, ошибку calendar write/read-back,
прерванный metadata commit, marker-last, неподвижный RTC и ARM/SET с
replay/wrong nonce/expiry/syntax. Ошибка RTC не вызывает обращения к
измерительной подсистеме; adapter не имеет зависимостей от DS18B20.

Обычный и диагностический Host CTest: **23/23**, включая новый
`rtc_adapter`. ARM normal не содержит определённых `tl_rtc_*` или `HAL_RTC*`
символов: объект и HAL RTC скомпилированы для проверки зависимостей, но
вырезаны `--gc-sections`, потому что runtime-путь их не вызывает.

| Образ | Flash (`text+data`), Б | RAM (`data+bss`), Б | BIN, Б | SHA-256 BIN |
| --- | ---: | ---: | ---: | --- |
| ARM normal | 58 976 | 10 248 | 58 988 | `F67B72E5F8BF677FCD5CC4D0945AA72CC04C811ABBC2DBDED973B15A7D1E77D5` |
| ARM diagnostic | 69 764 | 10 984 | 69 776 | `C9C305F2264DE2D922B471C9738922B49467E409CC778FD551E14FAEC627F473` |
| ARM RTC link-smoke, обычная оптимизация | 65 720 | 10 280 | 65 732 | `7A48EB63A238CF860C21B91C3B85DCE9621F6DF88E4835255B3B792C4F5686B9` |
| ARM RTC link-smoke, `MinSizeRel`/`-Os` | 35 072 | 10 284 | 35 084 | `FF49E7B0E93371CAB3E1F38935853E03F2876F59AD50F452BE6838BA636224ED` |

Все ARM link прошли проверку map: linker по-прежнему резервирует sectors 6–7
для CFG1 (`0x08040000…0x0807FFFF`). Normal BIN заканчивается на
`0x0800E66B`, поэтому остаётся в sectors 0–3. Полный RTC link-smoke без
оптимизации превышает ориентир 64 KiB на 184 B по Flash (`text+data`) и на
196 B по длине BIN; приложение автоматически не переносилось в sector 4.
Полный `-Os` smoke имеет запас 30 464 B по Flash до 64 KiB. Выбор `-Os` для
production не сделан: он требует отдельного решения и полноценной аппаратной
регрессии.

### Условия T3-B

До подключения к реальному приложению нужны отдельное согласование и
hardware-приёмка: безопасное чтение BDCR, LSE startup/PC14-PC15, VBAT
retention, read/write UTC, interrupted write, Reset и power cycle, затем
проверка progression через `RtcTrustCore`. Отдельно требуется решение по
оптимизации/Flash budget и проект маршрутизации service line для USART1.

## Квалификация `-Os` и подготовка интеграции RTC (Stage 4C.4-T3-A-R1)

### Фактическая конфигурация

Штатный ARM build type пуст: фактически это `-O0` без `NDEBUG`. Отдельный
`MinSizeRel` добавляет только `-Os -DNDEBUG`; он не включает LTO. В обоих
вариантах остаются одинаковыми target `cortex-m4`, Thumb, hard-float
`fpv4-sp-d16`, `-ffunction-sections`, `-fdata-sections` и linker
`--gc-sections`, тот же linker script, MCU macros и RS-485 baud 115200.
Дополнительных hardware-компонентов или feature macros в `MinSizeRel` нет.

`NDEBUG` не меняет production-код: поиск `assert()`/`<assert.h>` нашёл их
только в host-тестах. Чтобы host-тесты по-прежнему были настоящими проверками
при `-Werror`, CMake добавляет `-UNDEBUG` **только** test executables;
`tl_model` в этом прогоне всё равно компилируется с `-Os -DNDEBUG`. Это
исправляет тестовую инфраструктуру, а не поведение Firmware и не затрагивает
ARM target.

### Результаты повторных сборок

До T3-B все normal и diagnostic Host CTest прошли **23/23**. Отдельный optimized host
CTest также прошёл **23/23**; в нём выполнены DeviceIdentity,
TelemetrySnapshot, encoder Galileosky, RTC Trust, UTC Anchor,
MeasurementCycle, RTC adapter, UTC service, DS18B20, Nextion, CFG1 и RS-485
тесты. Различий результата между флагами не обнаружено.

| Образ | Flash (`text+data`), Б | RAM (`data+bss`), Б | BIN, Б | Последний адрес BIN | SHA-256 BIN |
| --- | ---: | ---: | ---: | --- | --- |
| ARM normal (`-O0`) | 58 976 | 10 248 | 58 988 | `0x0800E66B` | `F67B72E5F8BF677FCD5CC4D0945AA72CC04C811ABBC2DBDED973B15A7D1E77D5` |
| ARM diagnostic (`-O0`) | 69 764 | 10 984 | 69 776 | `0x0801108F` | `C9C305F2264DE2D922B471C9738922B49467E409CC778FD551E14FAEC627F473` |
| ARM normal `-Os` | 31 760 | 10 252 | 31 772 | `0x08007C1B` | `C35C60D615A9B338FCBD00458D6C5300697EF8A7EDA90EF9D29010B845652AB7` |
| Полный Stage 4C RTC link-smoke `-O0` | 65 720 | 10 280 | 65 732 | `0x080100C3` | `7A48EB63A238CF860C21B91C3B85DCE9621F6DF88E4835255B3B792C4F5686B9` |
| Полный Stage 4C RTC link-smoke `-Os` | 35 072 | 10 284 | 35 084 | `0x0800890B` | `FF49E7B0E93371CAB3E1F38935853E03F2876F59AD50F452BE6838BA636224ED` |

Разница normal: `-Os` сокращает Flash на 27 216 B (46,15 %) и BIN на те же
27 216 B; RAM больше на 4 B. Для полного RTC smoke сокращение Flash равно
30 648 B (46,63 %). Причина — оптимизация кода/данных и более эффективная
компоновка `--gc-sections`; не LTO и не исключение периферии. Так как в
production sources нет assert, `NDEBUG` не является источником этой разницы.

`-Os` normal оставляет 33 776 B по Flash (`text+data`) до `0x08010000`; полный
RTC smoke оставляет 30 464 B. Векторы остаются с MSP `0x20020000`; Reset
Handler в `-Os` расположен по `0x08000B0C`. Оба optimized образа полностью в
sectors 0–3. Diagnostic `-O0` по-прежнему превышает 64 KiB и не является
кандидатом на установку. Все проверенные map сохраняют sector 6/7 для CFG1,
не изменяют vector table или формат journal; linker script не менялся.

### Аудит участков, чувствительных к оптимизации

- **1-Wire/DS18B20.** Микросекундные интервалы измеряются TIM2, а не числом
  инструкций. Доступ к GPIO/TIM идёт через volatile CMSIS/HAL registers,
  короткие slots закрыты сохранением PRIMASK. Conversion/read state machine
  использует unsigned `uint32_t` time arithmetic; обнаружен не был код,
  зависящий от `-O0`.
- **USART6/RS-485.** DMA producer counter читает volatile NDTR, а
  `completed_cycles`, ring indexes и flags между IRQ/main помечены volatile.
  Снимок counter обрамляет NDTR read, PB4 DE/RE переключается после TC, и
  bytes во время TX намеренно отбрасываются. Очередь принадлежит foreground;
  повторного enqueue в IRQ нет.
- **Nextion/USART1.** ISR публикует байт в SPSC ring с volatile head/tail,
  parsing/callback выполняются только из `poll()`. `rx_armed` и `tx_busy`
  volatile; готовые CRLF и binary `FF FF FF` frames имеют строго ограниченные
  буферы. Никакой зависимости от assert или длительности инструкции не
  найдено.
- **CFG1 и модель времени.** CRC/encode работают с явными unsigned типами,
  checksums и marker-last commit не зависят от struct packing. RTC Trust,
  UTC Anchor и MeasurementCycle используют defined unsigned wrap; adapter
  остаётся изолированным до будущего подключения.

Это статический аудит, не заменяющий аппаратную проверку таймингов 1-Wire,
UART и DMA на оптимизированном бинарном образе.

### Safety RTC и будущая маршрутизация UTC

Повторно проверен будущий boot-path: в adapter нет `BDRST`,
`HAL_RTC_DeInit()`, `HAL_RCCEx_PeriphCLKConfig()` или записи календаря/BKP при
обычном boot. Для `RTCSEL=LSE`, `LSERDY=1`, `RTCEN=1` adapter только читает
clock/calendar/BKP. Старые RC-F4 marker `0x52544301` либо повреждённые
metadata дают `UNTRUSTED`; backup domain и календарь остаются без изменений.

Существующий parser принимает ASCII только после полного `CRLF`, ожидает
строго `TR,` и далее `B,`/`C,`/`O,`/`N,`/`T,`; BIND уже имеет строгие поля.
Безопасная интеграция T3-B: добавить отдельный complete-line demultiplexer
перед текущим `TR,` parser, принимающий сервисный канал только при точном
ASCII prefix `UTC,` и длине не более 47 B. Он формирует foreground event, а
не вызывает RTC из ISR; `utc_service` затем ещё раз проверяет полную строку,
одноразовый nonce и 30-s expiry. Все остальные строки остаются Nextion либо
invalid frame. Ответ сервиса должен попасть в отдельный TX class, не ACK
binding/commit и не блокирующий DS18B20. Runtime USART1 на этом этапе не
изменялся.

### План аппаратной квалификации будущего `-Os` образа

1. Отдельно подтвердить BIN/SHA, снять read-only backup Flash и sectors 4–7.
2. Только после отдельного разрешения адресно стереть application sectors
   0–3, записать BIN с `--skipErase`, сделать независимый read-back и
   побайтовое сравнение; затем проверить неизменность CFG1.
3. После одного контролируемого запуска проверить boot, CFG1 `FLASH3`,
   минимум 30 циклов DS18B20, 1-Wire timing, Nextion/GETCFG/GETSENSORS и
   отсутствие случайной USART6 передачи.
4. Проверить USART6 Circular DMA RX/TX, PB4 DE/RE и отсутствие регрессии
   UART1; провести длительное наблюдение.
5. Отдельно, уже после интеграции RTC, проверять BDCR/LSE/VBAT, UTC set,
   marker interruption, software reset и power cycle.

## Интеграция RTC Trust и UTC Anchor (Stage 4C.4-T3-B)

T3-B добавляет чистый orchestration-модуль `utc_time_service`. Он связывает
существующие `RtcAdapter`, `RtcTrustCore` и `UtcAnchor`, но **не вызывается**
из `tl_app_init()` или `tl_app_poll()`. Поэтому штатная Firmware на Nucleo
после T3-B не получает нового обращения к RTC, UTC, USART1, DS18B20, CFG1 или
Nextion; подключение этого API в runtime — отдельный следующий этап.

### Read-only boot и состояния доверия

Для boot-проверки добавлен узкий read-only путь
`tl_rtc_adapter_get_diagnostics_read_only()`. Он допускает только уже
работающий `RTCSEL=LSE`, `LSERDY=1`, `RTCEN=1`, читает календарь и
`BKP0R…BKP2R`, но не включает DBP, не инициализирует пустой domain и не пишет
BDCR, календарь или backup-регистры.

`tl_utc_time_service_init()` получает отметки `HAL_GetTick()` непосредственно
до и после чтения. Результат работы:

| Условие boot | Состояние `RtcTrustCore` | UTC |
| --- | --- | --- |
| Нет metadata либо marker/CRC не Logger | `UNTRUSTED` | запрещён |
| Старые RC-F4 metadata, в том числе `0x52544301` | `UNTRUSTED` | запрещён |
| Валидные Logger metadata и календарь | `VERIFYING` | запрещён |
| Не менее 1200 ms правдоподобного продвижения RTC | `TRUSTED` | разрешён |
| Ошибка adapter, чтения или неоднозначная шкала ticks | `FAULT` | запрещён |
| RTC неподвижен до timeout | `UNTRUSTED` | запрещён |
| RTC идёт назад после доверия | `FAULT` | запрещён |

Таким образом календарь RC-F4 может быть физически исправен и продолжать
движение, но не мигрируется автоматически из локального времени в UTC. На
таком boot fake-тест фиксирует неизменность календаря и всех трёх BKP слов.

### Anchor и метка измерения

При каждом успешном `poll()` в `TRUSTED` сервис обновляет anchor из
наблюдаемого Unix seconds и середины интервала `HAL_GetTick()` до/после чтения
RTC. Это не заявляет миллисекундную точность: календарь RTC имеет квант 1 s,
а дополнительная неопределённость ограничена половиной длительности чтения.
Значение Unix seconds — консервативная секундная метка; будущий encoder не
должен представлять её как независимую измеренную миллисекунду.

Lookup поддерживает измерения, произошедшие до отправки пакета, включая
безопасный переход `HAL_GetTick()` через zero. Anchor должен обновляться
периодическим `poll()` чаще семи суток; lookup старше
`TL_UTC_ANCHOR_MAX_AGE_MS` отклоняется. Точно половина диапазона `uint32_t`
считается неоднозначной и отклоняется. Полный 49,7-дневный оборот по одному
32-bit timestamp математически неотличим от малого интервала, поэтому
обязательное семидневное обновление является частью контракта, а не просто
оптимизацией.

Потеря trust или ручная инвалидация немедленно очищает anchor. Старый anchor
не используется после обратного хода RTC, ошибки чтения или новой UTC setup.

### UTC setup

`utc_service` по-прежнему только разбирает `UTC,ARM` / `UTC,SET,...` и не
подключён к USART1. После будущей успешной авторизации его результат
передаётся в `tl_utc_time_service_apply_setup()`: старый anchor очищается,
adapter выполняет уже существующую marker-last запись, а trust возвращается в
`VERIFYING`. Новый UTC становится доступен лишь после последующего
неблокирующего подтверждения хода RTC. Ошибка или неавторизованный SET
оставляет время недоверенным.

### Программная приёмка

Новый `utc_time_service_test` использует существующий `rtc_fake` и покрывает:
RC-F4 metadata без записи, пустые/повреждённые metadata, boot Logger,
VERIFYING→TRUSTED через 1200 ms, неподвижный и обратный RTC, ошибку чтения,
инвалидацию anchor, повторный SET назад, lookup измерения до отправки,
wrap-around `HAL_GetTick()`, seven-day expiry и точную двусмысленную границу.
Тест не моделирует успешность железа и не скрывает ошибки adapter.

Для будущего runtime-подключения нужны: единственный владелец
`TlUtcTimeService` в приложении, два чтения `HAL_GetTick()` вокруг каждого
adapter poll, отдельный foreground route complete-line `UTC,` после
демультиплексирования Nextion, а также hardware-приёмка BDCR/LSE/VBAT и
marker-last setup. Никаких из этих изменений T3-B не вносит.

### Результаты программной приёмки T3-B

После добавления service во всех трёх host-конфигурациях выполнено **24/24**
CTest: normal, `TL_ENABLE_FLASH_DIAGNOSTICS=ON` и `MinSizeRel` (`-Os`).
Diagnostic-конфигурация проверяет тот же чистый API и не открывает mailbox,
UART либо RTC hardware.

Собраны три ARM-варианта; linker map каждого содержит symbols резерва CFG1
начиная с `0x08040000` и `0x08060000`, поэтому sectors 6–7 не доступны
приложению.

| Образ T3-B | Flash (`text+data`), Б | RAM (`data+bss`), Б | BIN, Б | Последний адрес BIN | SHA-256 BIN |
| --- | ---: | ---: | ---: | --- | --- |
| ARM normal (`-O0`) | 58 976 | 10 248 | 58 988 | `0x0800E66B` | `F67B72E5F8BF677FCD5CC4D0945AA72CC04C811ABBC2DBDED973B15A7D1E77D5` |
| ARM normal (`-Os`) | 31 760 | 10 252 | 31 772 | `0x08007C1B` | `C35C60D615A9B338FCBD00458D6C5300697EF8A7EDA90EF9D29010B845652AB7` |
| ARM full time link-smoke (`-Os`) | 36 332 | 10 284 | 36 344 | `0x08008DF7` | `FEDBB84FFCE113EC345FC952995B95CB253461D021EE7D4CF1018DFAAC7D2FA7` |

В обычных ARM ELF symbols `tl_utc_time_service_*` отсутствуют вследствие
`--gc-sections`: T3-B намеренно не добавляет runtime вызов. В smoke-образе
symbols и `tl_time_model_link_smoke` присутствуют, что подтверждает
компоновку полного пути без включения его в штатную Firmware.

До начала sector 4 (`0x08010000`) по фактической длине BIN остаётся: 6 548 B
для normal `-O0`, 33 764 B для normal `-Os` и 29 192 B для полного T3-B
link-smoke `-Os`. Следовательно даже smoke-образ не пересекает границу
application sectors 0–3.

## Runtime observe-only UTC (Stage 4C.4-T3-BI)

T3-BI добавляет `utc_runtime`: неблокирующий владелец уже существующего
`utc_time_service`. Это не включает установку времени и не меняет протокол
`UTC,ARM` / `UTC,SET`; parser по-прежнему не подключён к USART1.

### Явно отделённый экспериментальный режим

Новая CMake option `TL_ENABLE_UTC_RUNTIME_OBSERVE_ONLY` по умолчанию `OFF`.
Следовательно утверждённый production preset не получает нового RTC пути.
Только отдельная экспериментальная ARM-конфигурация с явным `ON`:

1. после запуска DS18B20, Nextion и пассивного RS-485 создаёт RTC adapter;
2. выполняет одно read-only наблюдение в `tl_app_init()`;
3. вызывает `tl_utc_runtime_poll()` после всех обычных работ main-loop не
   чаще раза в 500 ms;
4. выдаёт diagnostics через `tl_app_utc_time_diagnostics()`.

`TlUtcRuntime` не задерживает 1200 ms: `VERIFYING` продвигается только
последующими вызовами poll. В `UNTRUSTED` и `FAULT` сервис больше не читает
RTC; это сохраняет fail-safe работу датчиков при legacy metadata, ошибке или
остановленном календаре.

### Отсутствие destructive RTC path

Для experimental runtime используется не общий writer adapter, а
`tl_rtc_stm32_make_observer_adapter()`. Его callbacks календарной записи,
BKP-записи, включения DBP и initialisation пустого domain всегда возвращают
отказ до обращения к MCU. Остаются лишь read `RCC->BDCR`, `HAL_RTC_GetTime`,
`HAL_RTC_GetDate` и `HAL_RTCEx_BKUPRead`.

Поэтому этот путь не вызывает `BDRST`, `HAL_RTC_DeInit`, RTCSEL/LSE setup,
calendar set или BKP write. Legacy marker RC-F4 (`0x52544301`), пустые либо
повреждённые metadata дают `UNTRUSTED`; календарь не мигрируется из местного
времени в UTC. Корректные metadata Logger проходят `VERIFYING`, а после
правдоподобного продвижения календаря становятся `TRUSTED`. Если после
доверия RTC не движется 2200 ms, core теперь возвращается в `UNTRUSTED` и
немедленно очищает anchor; обратный ход остаётся `FAULT`.

### Приёмка T3-BI

`utc_runtime_test` использует существующий RTC fake и фиксирует каждую
попытку calendar/BKP/backup-access/empty-domain write. Он покрывает legacy
RC-F4, пустые metadata, RTCSEL=none/LSI, неготовый LSE, VERIFYING→TRUSTED,
остановку RTC, read error, anchor invalidation, частоту poll и независимый
измерительный цикл. Во всех сценариях эти счётчики записи остаются нулевыми.

Полные Host CTest normal, diagnostic и `-Os` проходят **25/25**. Собраны
штатные ARM normal и `-Os`, а также два отдельных experimental `-Os` образа:

| Образ T3-BI | Flash (`text+data`), Б | RAM (`data+bss`), Б | BIN, Б | Последний адрес | SHA-256 |
| --- | ---: | ---: | ---: | --- | --- |
| Штатный ARM normal | 58 976 | 10 248 | 58 988 | `0x0800E66B` | `F67B72E5F8BF677FCD5CC4D0945AA72CC04C811ABBC2DBDED973B15A7D1E77D5` |
| Штатный ARM `-Os` | 31 760 | 10 128 | 31 772 | `0x08007C1B` | `C35C60D615A9B338FCBD00458D6C5300697EF8A7EDA90EF9D29010B845652AB7` |
| Experimental observe-only `-Os` | 33 840 | 10 444 | 33 852 | `0x0800843B` | `43AC142CEAFB0A20EBC4A78601718B8E1E7435BA1565D6F9046010AF3D5DC029` |
| Experimental full runtime link-smoke `-Os` | 35 480 | 10 444 | 35 492 | `0x08008AA3` | `928192587C2CC05CE84E92A057278CC03524A855E6B3E7B2B806556286F847DA` |

В experimental runtime ELF присутствуют `tl_utc_runtime_init`,
`tl_utc_runtime_poll` и `tl_utc_time_service_*`, то есть integration не
опирается лишь на успешную компиляцию. В full smoke дополнительно присутствует
`tl_time_model_link_smoke`. В обоих experimental ELF нет symbols
`HAL_RTC_SetTime`, `HAL_RTC_SetDate`, `HAL_RTCEx_BKUPWrite` и STM32 backend
функций write/empty-domain initialization. Linker map всех образов сохраняет
границы CFG1 sectors 6–7 (`0x08040000`/`0x08060000`). До sector 4 остаётся
31 684 B у runtime и 30 044 B у full smoke.

### Условия будущего H1

Первый аппаратный запуск возможен только отдельным разрешением и только с
experimental observe-only BIN `43AC142C…3D5DC029`: до него проверить SHA,
vector table (MSP `0x20020000`, Reset vector `0x08000B0D`, то есть handler
`0x08000B0C`), read-only Flash/CFG1 и отсутствие активного COM/GDB. После
одного запуска наблюдать только LED, DS18B20, FLASH3/Nextion и read-only RTC
diagnostics. Остановить испытание при неожиданном изменении BDCR/calendar/BKP,
отсутствии обычного старта или любом влиянии на CFG1. Реальная UTC setup,
USART1 routing, TelemetrySnapshot UTC и Galileosky TX остаются последующими
этапами.

### Решение

**A — рекомендовать `-Os` для будущей штатной Firmware.** Программная
квалификация достаточна: full Stage 4C smoke устойчиво помещается в sectors
0–3 с запасом 30 464 B, host-регрессия проходит, а статический аудит не нашёл
зависимости production-кода от `-O0`. Решение не меняет текущий production
preset и не является аппаратным подтверждением: перевод preset и установка
на Nucleo разрешаются только отдельным этапом аппаратной регрессии.

## Диагностика пустого RTC backup domain (Stage 4C.4-H1-R1)

### Факты H1 и достоверность снимка

Единственная сессия STM32CubeProgrammer H1 сохранила read-only артефакты в
`artifacts/stage-4c4-h1-preflight-20261126-001`. Подключение было явно
запрошено как `port=SWD`, `freq=1000`, `mode=hotplug`; журнал подтверждает
`Connect mode: Hot Plug`, ST-LINK SN `0672FF575251717867225719`, напряжение
3.25 V и устройство STM32F446xx. Поле журнала `Reset mode: Software reset`
является настройкой средства, а не доказательством фактического выполнения
сброса: в команде отсутствовали `-rst`, erase, write и команды управления
ядром. Снимок регистров был получен после чтения Flash, непосредственно перед
`Disconnected`; он не доказывает непрерывность исполнения приложения между
подключением и чтением.

Прочитаны корректные физические адреса STM32F446:

| Регистр | Адрес | H1 |
| --- | --- | --- |
| `RCC_BDCR` | `0x40023870` (`RCC_BASE + 0x70`) | `0x00000000` |
| `RTC_TR` | `0x40002800` | `0x00000000` |
| `RTC_DR` | `0x40002804` | `0x00002101` |
| `RTC_CR` | `0x40002808` | `0x00000000` |
| `RTC_ISR` | `0x4000280C` | `0x00000007` |
| `BKP0R…BKP5R` | `0x40002850…0x40002864` | все `0x00000000` |

Device header `stm32f446xx.h` подтверждает маски: `LSEON=bit 0`,
`LSERDY=bit 1`, `RTCSEL=bits 9:8`, `RTCEN=bit 15`, `BDRST=bit 16`.
Следовательно на момент snapshot не выбраны ни LSE, ни LSI/HSE (`RTCSEL=0`),
RTC clock выключен, а LSE не запущен. DBP защищает **запись** backup domain;
он не делает чтение `RCC_BDCR` или RTC/BKP регистров по APB недостоверным.
Поэтому вывод о текущем неинициализированном clock domain имеет высокую
достоверность. Нулевые BKP0R…BKP5R дополнительно совместимы с пустым
metadata, но сами по себе не устанавливают причину такого состояния.

Read-only Flash подтвердило неизменность штатного `-Os` приложения и CFG1:
сектор 4 имеет SHA-256
`61AEC789EDC716C6ECD14101823BB954C8294910C759E2CF66EFF01DB4FDD867`, sectors
5–6 —
`B5A41C3758763BBEC72769FAB4A2533BF2DB0B6312D93D25A695F9E4B9E02260`, sector 7
— `F6E574ADFA18C18C9E5CF6D99200D2819F805FBED86BF8345519C7DF1B1AD163`.
Последний содержит подтверждённую CFG1 generation 410, `FLASH3` и ROM
`28C0465E00000039`. Никакая experimental Firmware H1 не устанавливалась.

### Причина пустого domain: что известно и что только возможно

RM0390 определяет reset value `RCC_BDCR` как нулевой и указывает, что его
backup bits не сбрасываются обычным внутренним или внешним Reset; для их
сброса нужен BDRST либо потеря питания backup domain. Поэтому наблюдение H1
не согласуется с гипотезой «обычный Reset Nucleo сам очистил RTC», но не
позволяет установить время или механизм очистки.

В RC-F4 LSE включался в `SystemClock_Config()`, а `MX_RTC_Init()` выбирал LSE
через `HAL_RCCEx_PeriphCLKConfig()` и включал RTC. Конфигурация RC-F4 также
задавала prescalers 127/255 и использовала BKP0R…BKP2R с marker
`0x52544301`; это согласуется с ранее подтверждённым оператором сохранением
RTC в том проекте. Явного `BDRST` в его application source не найдено.
Однако HAL helper при изменении ненулевого `RTCSEL` вызывает
`__HAL_RCC_BACKUPRESET_FORCE/RELEASE`; это потенциальный источник очистки
при переключении источника и именно поэтому он запрещён для Logger bootstrap.

Доказанные факты не позволяют выбрать одну причину: возможны прежний BDRST,
перерыв или некорректная топология VBAT, явная переинициализация другой
Firmware либо ранее незафиксированное воздействие. Разряд батарейки не
объявляется причиной. Установленная штатная Logger Firmware не вызывает
RTC runtime; её обычный ELF не содержит reachable RTC write path. Исходники
будущего `rtc_stm32.c` содержат bootstrap/write функции, но production preset
не подключает их к `tl_app_init()`.

### VBAT

Операторское подтверждение подключённой батареи и работы RTC в RC-F4
принимается как исходное свидетельство. Для STM32F446 допустимый VBAT равен
1.65…3.6 V. Дополнительное измерение не нужно для следующего безопасного
software этапа; оно потребуется только если bootstrap не получит `LSERDY`
или последующее испытание retention даст отрицательный результат. Тогда
оператор измеряет высокоомным мультиметром узел **VBAT MCU** относительно VSS
по актуальной схеме именно своей ревизии Nucleo MB1136 и одновременно VDD.
Не допускается касаться случайного корпуса, 5 V или менять SB45 по
предположению. На типовой Nucleo-F446RE SB45 может связывать VBAT с VDD;
фактическое состояние bridge сначала сверяется со схемой платы. При пустом
RTC проверка retention отключением VDD неинформативна и не планируется до
первичной инициализации.

### Политика безопасного bootstrap

Будущий режим использует существующий `RtcAdapter`; второго RTC driver не
создаётся. Он должен быть отдельным, opt-in путём и никогда не запускаться
из обычного `tl_app_init()` или `tl_app_poll()`.

1. До записи повторно считываются BDCR и BKP0R…BKP5R, а результаты сохраняются
   в диагностике.
2. Операция разрешается только при `RTCSEL=0`, `RTCEN=0` и известных пустых
   metadata. Ненулевые неизвестные слова BKP означают отказ без очистки.
3. После отдельной авторизации включается PWR/DBP; `BDRST` не используется.
4. Устанавливается только `LSEON`; `LSERDY` ожидается ограниченно, не более
   5000 ms. Timeout оставляет UTC недоверенным и не инициирует fallback LSI.
5. Пока `RTCSEL` остаётся нулём, выбирается LSE, затем включается `RTCEN`.
   Любое наблюдаемое LSI/HSE либо изменившийся `RTCSEL` — отказ без записи.
6. Настраиваются RTC prescalers 127/255 и выполняется read-back BDCR/PRER/CR.
   Календарь UTC и BKP metadata не записываются; trust остаётся `UNTRUSTED`,
   anchor отсутствует, Galileosky TX не запускается.

Существующий STM32 adapter уже содержит низкоуровневую защиту от смены
ненулевого RTCSEL и включает LSE только из пустого domain. Перед включением
режима его API следует расширить явной bootstrap-операцией и раздельным
статусом результата, а не переиспользовать `initialize()` неявно. Нужны
target-level проверки, что bootstrap ELF не содержит `BDRST`,
`HAL_RCCEx_PeriphCLKConfig`, `HAL_RTC_DeInit`, `HAL_RTC_SetTime`,
`HAL_RTC_SetDate` или `HAL_RTCEx_BKUPWrite`. Режимы должны быть изолированы:

| Режим | Допустимые действия |
| --- | --- |
| RTC Observe | только BDCR/calendar/BKP read |
| RTC Bootstrap | только явно авторизованное initial LSE/RTC/prescalers из `RTCSEL=0` |
| UTC Setup | отдельная авторизованная запись calendar и marker-last metadata |

Host-тесты будущего этапа: пустой domain с ready/timeout LSE; LSI/HSE/conflict;
ненулевые неизвестные BKP; отказ без authorisation; отсутствие calendar/BKP
write; неизменный `UNTRUSTED`; read-back configured LSE/prescalers. Регрессия
также проверяет, что DS18B20, Nextion, CFG1 и RS-485 не получают вызовов.

### Контрольные точки аппаратной приёмки

1. **CP1** — повторный read-only snapshot только при новой необходимости;
   H1 уже достаточно для исходного состояния.
2. **CP2** — отдельное разрешение на установку специально проверенной
   bootstrap Firmware; Flash-разрешение не включает записи RTC.
3. **CP3** — отдельное разрешение на единственный Reset/запуск образа.
4. **CP4** — отдельное разрешение на bootstrap write в backup domain.
5. **CP5** — read-only проверка LSEON/LSERDY, RTCSEL=LSE, RTCEN и prescalers;
   UTC по-прежнему не устанавливается.
6. **CP6** — отдельное согласование сервисной установки UTC и metadata.

H1-R1 не выполнял новых подключений к Nucleo, Flash/RTC/BKP записей, Reset,
изменений production Firmware, Git commit или push.

## Явный первоначальный запуск LSE/RTC (Stage 4C.4-T3-BR)

### API и границы полномочий

T3-BR устраняет прежнее неявное поведение `tl_rtc_adapter_initialize()`: при
`RTCSEL=0` эта функция теперь возвращает `TL_RTC_ADAPTER_RTC_NOT_CONFIGURED`
и ничего не записывает. Поэтому ни observe-only runtime, ни обычный boot,
ни будущая UTC setup не могут случайно включить RTC.

Добавлен единственный отдельный API:

```c
TlRtcAdapterStatus tl_rtc_adapter_bootstrap(TlRtcAdapter *adapter,
                                            bool authorized);
```

Значение `authorized` — необходимое, но не достаточное условие: bootstrap
сначала проверяет целевой MCU, BDCR и все BKP0R…BKP19. `false` завершается
`NOT_AUTHORIZED` без обращения к backup domain. Ненулевое неизвестное слово
BKP даёт `BOOTSTRAP_METADATA_NOT_EMPTY`; LSI/HSE —
`CLOCK_SOURCE_CONFLICT`; недоступный MCU — `UNSUPPORTED_TARGET`. Обычный
путь наблюдения использует `tl_rtc_stm32_make_observer_adapter()` и сохраняет
запрет всех write callbacks. Новый
`tl_rtc_stm32_make_bootstrap_adapter()` разрешает только DBP/LSE/RTC/prescaler
path, но по-прежнему отказывает calendar и BKP writes. Полный writer adapter
для будущего UTC setup остаётся отдельным.

Ни один из этих режимов не связан с `tl_app_init()`, `tl_app_poll()`, USART1,
USART6 или HMI. Единственный будущий способ аппаратного запуска — отдельный
сервисный commissioning path с одноразовой авторизацией операции и отдельным
разрешением оператора; прямой вызов через GDB и CMake-флаг как эксплуатационный
переключатель не допускаются. T3-BR такой path не реализует.

### Регистровая последовательность и отказ

При `authorized=true` допустим ровно путь `RTCSEL=0`:

1. read BDCR и BKP0R…BKP19;
2. включение PWR/DBP;
3. повторный read BDCR;
4. LSEON и ожидание LSERDY до 5000 ms;
5. выбор `RTCSEL=LSE`, затем RTCEN;
6. RTC initialization mode и prescalers 127/255 через существующий STM32 HAL
   backend;
7. read-back BDCR; затем восстановление write protection DBP.

Вызов не устанавливает календарь, не пишет BKP, не создаёт UTC anchor и не
меняет `RtcTrustCore` из `UNTRUSTED`. `BDRST`,
`HAL_RCCEx_PeriphCLKConfig()`, `HAL_RTC_DeInit()` и переключение ненулевого
RTCSEL не используются. Ошибка LSE, DBP, prescaler либо read-back завершает
операцию с диагностическим кодом и без destructive rollback. Если частичная
операция уже выбрала LSE, следующая попытка не пытается менять RTCSEL: она
видит LSE/RTC disabled и возвращает `RTC_DISABLED`.

| Исходное состояние | Bootstrap |
| --- | --- |
| `RTCSEL=0`, BKP0…19 все нули | разрешён только при `authorized=true` |
| `RTCSEL=0`, неизвестный ненулевой BKP | отказ без очистки |
| LSE, LSERDY=1, RTCEN=1 | успех без новых записей (идемпотентность) |
| LSE, LSERDY=0 | `LSE_NOT_READY`, без переключения source |
| LSE, RTCEN=0 | `RTC_DISABLED`, без repair/reset |
| LSI, HSE или unexpected source | `CLOCK_SOURCE_CONFLICT`, без записи |

### Host-приёмка

`TlRtcFake` расширен до BKP0…BKP19 и журнала действий: отдельно видны reads
BDCR/BKP, DBP enable/disable, initialisation domain, calendar/BKP writes,
попытки изменения RTCSEL, prescaler и BDRST. Тесты фиксируют успешный пустой
bootstrap, отсутствие authorization, неподдерживаемый target, LSI/HSE,
LSE-not-ready, DBP failure, timeout/configuration failure, read-back failure,
ненулевой BKP19, partial configuration и повторный вызов. Во всех bootstrap
сценариях calendar write, BKP write и BDRST attempt остаются нулевыми; при
ошибке RTC никакая измерительная модель не блокируется.

| Конфигурация host | Результат |
| --- | --- |
| normal | 25/25 CTest passed |
| `TL_ENABLE_FLASH_DIAGNOSTICS=ON` | 25/25 CTest passed |
| MinSizeRel (`-Os`) | 25/25 CTest passed |

Предыдущий `build/stage-4c4-t3b-host-minsize` имел старое повреждение объектов
(`multiple definition of main` при линковке); исходники не менялись ради
обхода. Независимая чистая конфигурация
`build/stage-4c4-t3br-host-minsize` прошла полностью.

### ARM link-smoke

Штатная Firmware не включает bootstrap runtime. Отдельный target с
`TL_RTC_BOOTSTRAP_LINK_SMOKE=ON` удерживает
`tl_rtc_adapter_bootstrap`, `tl_rtc_stm32_make_bootstrap_adapter` и
`tl_rtc_bootstrap_link_smoke`, но `main()` его не вызывает. В этом ELF нет
определённых symbols `HAL_RTC_SetTime`, `HAL_RTC_SetDate`,
`HAL_RTCEx_BKUPWrite`, `HAL_RTC_DeInit` или
`HAL_RCCEx_PeriphCLKConfig`.

| Образ | Flash (`text+data`), Б | RAM (`data+bss`), Б | BIN, Б | Последний адрес | SHA-256 BIN |
| --- | ---: | ---: | ---: | --- | --- |
| ARM normal | 58 976 | 10 248 | 58 988 | `0x0800E66B` | `F67B72E5F8BF677FCD5CC4D0945AA72CC04C811ABBC2DBDED973B15A7D1E77D5` |
| Штатный ARM `-Os` | 31 760 | 10 252 | 31 772 | `0x08007C1B` | `C35C60D615A9B338FCBD00458D6C5300697EF8A7EDA90EF9D29010B845652AB7` |
| Bootstrap link-smoke `-Os` | 33 192 | 10 284 | 33 204 | `0x080081B3` | `2CB4342AF893A37BE2843CBAB619CB7E2DEC2454F87BE147B3F79E8FF08A84C1` |

Bootstrap link-smoke оставляет 32 332 B до начала sector 4 (`0x08010000`).
Linker map штатного и smoke образов сохраняет границы CFG1 sectors 6–7:
`0x08040000` и `0x08060000`. T3-BR не устанавливал Firmware, не подключался к
Nucleo, не выполнял Flash/CFG1/RTC операций, Reset, COM, Git commit или push.

### План H1-B

Будущая аппаратная приёмка разделяется строго: CP1 read-only preflight; CP2
отдельное разрешение на Flash; CP3 отдельное разрешение на Reset/старт; CP4
отдельное разрешение на конкретный bootstrap write; CP5 read-only BDCR/PRER
verification; CP6 отдельное разрешение на UTC setup. Ни один шаг не включает
следующий автоматически.

## T3-BC-R1: фактическая полярность B1 commissioning

Аппаратная приёмка H1-B зафиксировала уровень `PC13=1` при физически
отпущенной B1 и `PC13=0` при физически нажатой B1. Первая реализация T3-BC
ошибочно передавала HIGH в commissioning state machine как `pressed=true`.
Из-за обязательного начального отпускания автомат оставался в `DISABLED` и
bootstrap не вызывался. Это не изменило `RCC_BDCR`, RTC, BKP или CFG1.

R1 оставляет state machine без изменений: его вход `pressed=true` по-прежнему
означает физически нажатую кнопку. Единственное исправление находится на
аппаратной границе: `PC13 HIGH -> pressed=false`, `PC13 LOW -> pressed=true`.
Host `rtc_commissioning_test` теперь проверяет raw-полярность, boot при
постоянных HIGH и LOW, успешную двухфазную последовательность через реальные
уровни PC13, debounce, короткое нажатие, отсутствие отпускания после ARM и
истечение окна подтверждения. До новой аппаратной приёмки запрещены нажатия
B1; прежний commissioning BIN не использовать.

Заключительная программная приёмка R1: normal, diagnostic и MinSizeRel host
CTest прошли по 26/26. В normal и observe-only `-Os` commissioning symbols
отсутствуют; их прежние SHA-256 не изменились. В commissioning `-Os` ELF
присутствует только один electrical adapter
`tl_rtc_commissioning_pressed_from_pc13_level()`, который компилируется в
инверсию одного булевого значения. State machine и `tl_rtc_adapter_bootstrap()`
не менялись.

| Параметр исправленного commissioning `-Os` | Значение |
| --- | --- |
| Flash (`text + data`) | 33 616 B |
| RAM (`data + bss`) | 10 396 B |
| BIN | 33 628 B |
| SHA-256 BIN | `800105D467EC0D9F6C1E219792D568D230D9970E6CA57E9E409DB573EC950564` |
| Последний адрес | `0x0800835B` |
| Запас до sector 4 (`0x08010000`) | 31 908 B |
| MSP / Reset_Handler | `0x20020000` / `0x08000B21` |

Linker map по-прежнему резервирует journal sectors 6--7 начиная с
`0x08040000` и `0x08060000`. В исправленном ELF не определены
`HAL_RTC_SetTime`, `HAL_RTC_SetDate`, `HAL_RTCEx_BKUPWrite`,
`HAL_RCCEx_PeriphCLKConfig` или `HAL_RTC_DeInit`; новый путь Galileosky TX
не добавлен. Повторная H1-B начинается заново с CP1 и нового отдельного
разрешения на каждый CP; ранее установленный ошибочный BIN использовать нельзя.

## T3-BC: однократный commissioning RTC bootstrap

T3-BC добавляет отдельный commissioning-механизм, но не меняет штатный
маршрут запуска. На Nucleo-STM32F446RE используется только B1 USER: по
официальной схеме MB1136 DEFAULT C03 это `PC13`; аппаратная приёмка R1
подтвердила активный низкий уровень. Текущий `.ioc` до T3-BC не назначал
PC13; `PA5`, `PB4`, `PB5`, `PA9/PA10`, `PC6/PC7` остаются прежними. Вход PC13
конфигурируется с `GPIO_NOPULL` только при
`TL_ENABLE_RTC_BOOTSTRAP_COMMISSIONING=ON`; EXTI не используется.

Обычная и observe-only Firmware передают в этот модуль нулевой флаг и не
создают bootstrap adapter. Поэтому они не содержат достижимого вызова
`tl_rtc_adapter_bootstrap(..., true)`. Единственный production-reachable
маршрут доступен лишь в специальном commissioning ARM-образе:

1. B1 должна быть стабильно отпущена после boot;
2. первое удержание не менее 2000 ms переводит `IDLE -> ARMING -> ARMED`;
3. отпускание открывает окно CONFIRM длительностью 5000 ms;
4. второе независимое удержание не менее 2000 ms переводит в `EXECUTING`;
5. адаптер получает ровно одну авторизованную попытку;
6. итог становится терминальным `SUCCEEDED` либо `FAILED` до нового boot.

`DISABLED`, `IDLE`, `ARMING`, `ARMED`, `CONFIRMING`, `EXECUTING`,
`SUCCEEDED`, `FAILED` реализованы в переносимом
`rtc_commissioning.h/.c`. Debounce равен 30 ms, разности времени unsigned и
корректны при rollover `HAL_GetTick()`. Все ожидания кнопки — foreground poll
без задержки DS18B20, Nextion или USART6. Постоянно нажатая B1 после Reset не
принимается до первого устойчивого отпускания.

До `EXECUTING` нет операции RTC. В `EXECUTING` вызывается только уже
проверенный bootstrap adapter: он повторно читает BDCR/BKP0…BKP19, допускает
только пустой `RTCSEL=0`, не применяет `BDRST`, не меняет выбранный источник,
не пишет calendar/BKP и всегда возвращает DBP protection. UTC setup,
Galileosky TX, CFG1 и Flash из commissioning не вызываются. Read-only
diagnostics содержит состояние автомата, попытки, adapter status, BDCR до/после
и признаки LSERDY/prescaler setup.

Ограничение: существующий проверенный backend ожидает LSERDY синхронно до
5000 ms только после второй физической команды. Это не влияет на ожидание
кнопки, однако на подтверждённой попытке может задержать foreground DS18B20,
Nextion и USART6. Неблокирующее разбиение LSE ожидания потребовало бы
переработки adapter/backend и не скрыто в T3-BC; оно остаётся критерием
наблюдения H1-B.

Новый host `rtc_commissioning_test` проверяет boot без вызова, debounce,
длинное первое и второе удержание, постоянно нажатую кнопку, неверную
последовательность, одиночность попытки, metadata refusal, отсутствие calendar
/BKP/BDRST writes и rollover. Существующий `rtc_adapter_test` дополнительно
покрывает MCU refusal, LSE/LSI/HSE конфликты, empty-domain timeout и
идемпотентный LSE путь.

### План аппаратной H1-B

1. **CP1:** read-only BDCR/BKP/Flash preflight и подтверждение пустого RTC.
2. **CP2:** отдельное разрешение на установку только проверенного
   commissioning BIN с контролем sectors 4–7.
3. **CP3:** отдельное разрешение на один Reset: B1 не нажата; подтвердить, что
   bootstrap не происходит.
4. **CP4:** отдельное разрешение на двухфазную физическую последовательность
   B1 и одну RTC bootstrap attempt.
5. **CP5:** read-only проверка LSERDY, RTCSEL=LSE, RTCEN, PRER=127/255,
   пустых metadata, UNTRUSTED trust state и CFG1.
6. **CP6:** UTC setup — иной будущий этап и отдельное разрешение.

Каждая контрольная точка останавливает процесс: Flash, Reset и RTC write не
переходят автоматически к следующему шагу.

### Ресурсы T3-BC ARM

Все образы прошли map-check: приложение остаётся ниже `0x08010000`, а linker
сохраняет journal regions `0x08040000` (sector 6) и `0x08060000` (sector 7).

| Образ | Flash (`text+data`), Б | RAM (`data+bss`), Б | BIN, Б | Последний адрес | Запас до sector 4, Б | SHA-256 BIN |
| --- | ---: | ---: | ---: | --- | ---: | --- |
| normal | 58 976 | 10 248 | 58 988 | `0x0800E66B` | 6 548 | `F67B72E5F8BF677FCD5CC4D0945AA72CC04C811ABBC2DBDED973B15A7D1E77D5` |
| normal `-Os` | 31 760 | 10 252 | 31 772 | `0x08007C1B` | 33 764 | `C35C60D615A9B338FCBD00458D6C5300697EF8A7EDA90EF9D29010B845652AB7` |
| observe-only `-Os` | 35 528 | 10 452 | 35 540 | `0x08008AD3` | 29 996 | `3A5C9C60C216D888CCC718390A416BEF5B268F34E8D0AED80B1CAFBF793A8B7D` |
| commissioning `-Os` | 33 604 | 10 396 | 33 616 | `0x0800834F` | 31 920 | `ECBE2C9EBA8FE2857F913DC8DD9054EA70E21DA6DAAF087B5A35FEE714CEF63D` |

Commissioning build имеет `TL_ENABLE_RTC_BOOTSTRAP_COMMISSIONING=ON`,
`TL_ENABLE_UTC_RUNTIME_OBSERVE_ONLY=OFF` и
`TL_RTC_BOOTSTRAP_LINK_SMOKE=OFF`. В normal `-Os` отсутствуют определённые
symbols `tl_rtc_adapter_bootstrap` и `tl_rtc_commissioning_*`; в commissioning
ELF bootstrap вызывается только статическим
`tl_app_execute_rtc_commissioning` из terminal-перехода автомата. В нём также
отсутствуют определённые `HAL_RTC_SetTime`, `HAL_RTC_SetDate`,
`HAL_RTCEx_BKUPWrite` и `HAL_RCCEx_PeriphCLKConfig`.

### Дополнение H1-B-D3: B2 RESET не является B1 USER

Заключение D3 уточнено до начала повторной аппаратной приёмки. Оператор во
время прежних физических последовательностей нажимал чёрную кнопку **B2
RESET**, а не синюю кнопку **B1 USER**. B2 подключена к `NRST` и вызывает
аппаратный Reset; commissioning её не обслуживает. Единственным входом
commissioning остаётся B1 USER на `PC13`: HIGH соответствует отпусканию,
LOW — физическому нажатию.

Поэтому снимок D3 с `state=IDLE`, `attempts=0`,
`last_status=NOT_AUTHORIZED`, `raw_changed_ms=26`,
`state_started_ms=56` и `RCC_BDCR=0` не свидетельствует о дефекте Firmware.
Он согласуется с тем, что B1 не нажималась, а `uwTick=65735` ms относится к
работе после последнего Reset через B2. Bootstrap фактически не запускался;
RTC, backup domain и CFG1 остались без изменений. Результат D3 не доказывает
непрерывность выполнения до нажатий B2 и не служит основанием изменять
полярность PC13 или алгоритм commissioning.

Повторная H1-B выполняется только через синюю B1 USER: одна двухфазная
последовательность с удержаниями не менее 2 s после debounce, без нажатия B2,
CubeProgrammer или GDB между физическим действием и последующим отдельным
read-only снимком. UTC setup остаётся запрещённым и не является частью
bootstrap.

## T3-U1-R1: экспериментальный интерфейс авторизованной установки UTC

### Основание и границы

H1-B-R2 аппаратно принял bootstrap RTC: LSE и RTC были включены, `RTCSEL=LSE`,
prescaler равен `127/255`, а календарь продолжал ход. До авторизованной
установки календарь остаётся исходным, поэтому trust state корректно остаётся
`UNTRUSTED`; сам ход RTC не является внешней синхронизацией UTC.

T3-U1-R1 создаёт отдельную **экспериментальную** конфигурацию
`TL_ENABLE_UTC_SETUP_COMMISSIONING=ON`. Она не заменяет штатный HMI и не
меняет его файл `temp-rec.HMI`. Генератор HMI с ключом `--utc-setup` создаёт
отдельные `temp-rec-utc-setup.HMI` и `src-utc-setup/`; они не предназначены
для загрузки в дисплей без следующего аппаратного этапа.

Штатная, observe-only и bootstrap-commissioning конфигурации взаимно
исключены с UTC Setup. В них callback сервисных строк не регистрируется:
полная строка с префиксом `UTC,` отвергается протоколом и не имеет достижимого
пути записи calendar или BKP. `TR,T` и весь существующий `TR,...` контракт
сохраняют прежнюю семантику.

### Реальный HMI и пользовательский маршрут

Модель контейнера HMI -- `NX8048K070_011` / `NX8048K070_011R`. Вместо новой
страницы эксперимент добавляет на существующей странице `clock` явно
отделяемую область «Установка UTC». Это не затрагивает страницы привязки
DS18B20. В области показаны предупреждение «UTC+00:00», состояние trust,
результат, nonce и оставшееся окно авторизации; при открытии страницы никакая
команда не посылается.

Nextion script не вычисляет Unix seconds: его 32-битная знаковая арифметика
не была бы безопасной после 2038. Оператор получает время от доверенного
внешнего источника, вводит **ровно 10 десятичных цифр Unix UTC seconds** в
пределах 2020--2099 и самостоятельно учитывает задержку до подтверждения.
HMI пересылает эту строку без преобразований. Тем самым значение
`2147483648` и все допустимые даты после 2038 не зависят от арифметики HMI.
`TR,T` не служит источником UTC, а часы Nextion не принимаются автоматически
как доверенное время STM32.

Последовательность оператора:

1. Ввести десятизначный epoch UTC и нажать «Запросить установку».
2. HMI передаёт `UTC,ARM\r\n` через `prints`/`printh`.
3. STM32 выдаёт nonce и остающийся срок через обычные команды свойств
   Nextion, каждая завершается `FF FF FF`.
4. Только после явного второго касания HMI передаёт
   `UTC,SET,<unix-seconds>,<nonce>\r\n`.
5. HMI показывает ответ `UNTRUSTED`, `VERIFYING`, `TRUSTED` или `FAULT`.

STM32 обновляет `clock.utcstate.txt`, `clock.utcinfo.txt`,
`clock.utcnonce.txt` и `clock.utcleft.val` через существующую очередь команд
Nextion. Никакие произвольные CRLF-строки обратно в HMI не посылаются.
Кнопка «Отмена» сбрасывает только локальные поля HMI; отдельная команда
отмены STM32 намеренно не добавлялась: без SET запись невозможна, а ARM nonce
однократен и истекает через 30 s. Nonce защищает от случайного повторного
касания и replay в данном сеансе, но не является криптографической
аутентификацией физического доступа.

### Firmware transaction и безопасность

`utc_setup_session` объединяет существующие `utc_runtime`, `utc_service` и
`utc_time_service` в foreground-обработчик полной строки. При разрешённом
SET он использует прежний `rtc_adapter` и marker-last BKP transaction:
инвалидация доверия, запись UTC calendar, read-back, metadata, marker-last
commit, `VERIFYING`, затем `TRUSTED` только после наблюдаемого продвижения
RTC. Ошибка calendar либо BKP оставляет состояние `UNTRUSTED`.

Парсер Nextion распознаёт сервисную строку только после полного CRLF в
foreground poll. Пустые, частичные и слишком длинные строки отвергаются;
обычный `TR,T` не передаётся сервисному callback. Ни RTC bootstrap, ни BDRST,
ни переключение `RTCSEL`, ни CFG1 COMMIT, ни Galileosky TX не добавлены.
DS18B20, ROM-binding, обновление температуры, USART6 и существующая очередь
Nextion не блокируются ожиданиями nonce.

### Программная приёмка T3-U1-R1

Host CTest normal, diagnostic и MinSizeRel прошли по 27/27. Новый
`utc_setup_session_test` проверяет ARM/nonce/SET, SET без ARM, неверный и
просроченный nonce, повтор SET, пустую/частичную/длинную строку, недопустимый
timestamp, `2147483648`, ошибку calendar, отказ marker-last BKP, `VERIFYING`,
переход в `TRUSTED` только после движения calendar и отсутствие записи при
boot. `nextion_protocol_test` дополнительно проверяет opt-in routing complete
UTC line и отсутствие смешения с `TR,T`.

Структурная проверка экспериментального HMI прошла: набор включает отдельное
10-символьное текстовое поле epoch, глобально сохраняемый nonce, только raw
`UTC,ARM`/`UTC,SET` в соответствующих кнопках и отсутствие `TR,T` в этом
маршруте. Базовый проект также прошёл прежнюю structural validation. Реальная
компиляция Nextion Editor в этом этапе не считается выполненной: редактор был
проверен как доступный, но его окно находилось за другим активным окном и
управляемое открытие/компиляция экспериментального файла не выполнялось.

### ARM-образы T3-U1-R1

Все четыре ARM-сборки завершены с `-fno-lto`; post-build map-check подтвердил
reservation CFG1 sectors 6--7 (`0x08040000` и `0x08060000`). Flash -- это
`text + data`, RAM -- `data + bss`, запас отсчитан до `0x08010000`.

| Образ | Flash, Б | RAM, Б | BIN, Б | Последний адрес | Запас, Б | SHA-256 BIN |
| --- | ---: | ---: | ---: | --- | ---: | --- |
| normal | 59 484 | 10 336 | 59 496 | `0x0800E867` | 6 040 | `C091F6CBEB0CE8EA719CEF80DCE57F8C104F1C200EBFDE588106C5593E8D9010` |
| normal `-Os` | 32 036 | 10 340 | 32 048 | `0x08007D2F` | 33 488 | `C890544A75C589FC10E746832AC0077258636674C94B4FB2623DADF4F999A9F1` |
| observe-only `-Os` | 34 164 | 10 540 | 34 176 | `0x0800857F` | 31 360 | `EDC473AC7482E9383E2C7554D3BE7B29BED4D5E06FD91A352B9C083C296CA5F2` |
| UTC Setup experimental `-Os` | 37 504 | 10 572 | 37 516 | `0x0800928B` | 28 020 | `6672EFDEB9BCF001A8496E92677E3990A5EDD20A1F0001351E741E02C54922BB` |

ELF audit: normal и observe-only не определяют `tl_utc_setup_session_handle`,
`tl_rtc_adapter_set_utc`, `HAL_RTC_SetTime`, `HAL_RTC_SetDate`,
`HAL_RTCEx_BKUPWrite`, `tl_rtc_adapter_bootstrap`,
`HAL_RCCEx_PeriphCLKConfig` или `HAL_RTC_DeInit`. В специальном ELF определены
только требуемые SET/BKP symbols; bootstrap symbols отсутствуют. Это
подтверждает изоляцию write-path от штатного и observe-only образов.

### План отдельной H1-U

1. Read-only preflight: установленный BIN, CFG1, RTC/BDCR и отсутствие
   активного commissioning.
2. Отдельное разрешение на установку только проверенного experimental BIN и,
   отдельно, HMI; до этого HMI в дисплей не загружается.
3. Один контролируемый запуск без автоматической установки UTC.
4. Отдельно проверяются ARM, срок nonce, отмена, SET, read-back calendar и
   BKP marker-last, затем переход `VERIFYING -> TRUSTED`.
5. Отдельно подтверждается сохранность DS18B20, FLASH3/CFG1, Nextion и
   отсутствие Galileosky TX; после испытания read-only аудит.

Ни H1-U, ни запись RTC/BKP, ни Flash/COM/Reset, ни commit/push не выполнялись
в T3-U1-R1.
