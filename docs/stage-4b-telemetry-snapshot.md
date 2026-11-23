# TL Stage 4B-P0 — модель TelemetrySnapshot

## Статус и границы

Документ фиксирует проектную архитектуру Stage 4B-P0 на основе Firmware
Stage 4A (`db4f516dd4e8f10c191b776101cd7ba5f98219a7`). Это не реализация и
не меняет CFG1, DS18B20, Nextion, USART6 или Flash.

Цель Stage 4B — предоставить будущему encoder независимый, неизменяемый после
создания снимок десяти логических каналов. Stage 4B не создаёт Galileosky или
Modbus RTU кадры, не отправляет данные, не ждёт ACK и не отображает доставку
на Nextion.

## Фактические источники данных

```
1-Wire / DS18B20
  -> TlDs18b20Service.devices[10]
  -> tl_channel_refresh_measurements()
  -> TlChannelModel.measurement[10]
  -> Nextion и будущий TelemetrySnapshot

CFG1 -> TlConfigJournal -> TlChannelModel.committed[10]
                         -> tl_channel_refresh_measurements()
```

`TlDs18b20Service` владеет реестром физических ROM и результатами измерений:
`present`, `measurement_valid`, `has_valid_measurement`, `temperature_x100`,
`measurement_timestamp_ms` и `status`. Поиск ROM повторяется по умолчанию раз
в 5 s; цикл измерения стартует раз в 1 s, ожидает conversion 750 ms и имеет
timeout 800 ms.

`TlChannelModel` содержит ровно десять постоянных логических позиций `0..9`.
У него раздельные `committed[10]` и `draft[10]` конфигурации, а также
`measurement[10]`. В `tl_app_poll()` сначала вызывается `tl_ds18b20_poll()`,
затем `tl_channel_refresh_measurements()`. Поэтому измерения для одного
прохода main-loop уже сопоставлены с committed ROM-привязкой до использования
Nextion или будущей телеметрией.

CFG1 при загрузке заменяет только `committed` и `draft`; номера поколения
журнала в `TlChannelModel` нет. `TlChannelSnapshot`, существующий для Nextion,
не подходит как API телеметрии: его `generation` — номер передачи снимка HMI,
а не generation CFG1, и он включает физический реестр датчиков, не требуемый
телеметрии десяти логических каналов.

## Семантика канала

Снимок обязан сохранять независимые признаки, не сводя их к одному enum.

| Признак | Источник | Значение |
| --- | --- | --- |
| `enabled` | `committed.enabled` | Логический канал разрешён оператором. |
| `bound` | `committed.assigned` | За каналом закреплён валидный ROM. |
| `present` | найденное устройство с закреплённым ROM | Этот датчик присутствует в последнем discovery. |
| `valid` | `present && has_valid_measurement` | Есть CRC-проверенное последнее значение именно от присутствующего датчика. |
| `fresh` | `valid && age <= 3000 ms` | Последнее корректное значение ещё актуально. |
| `last_error` | последний `TlDs18b20Status` | Последняя известная причина состояния физического датчика. |

`measurement_valid` намеренно не публикуется как `valid`: сервис очищает его
между discovery/Convert T и следующим scratchpad read. `has_valid_measurement`
сохраняет последнее CRC-проверенное значение. Иначе нормальный цикл поиска
кратковременно превращал бы каждый рабочий канал в ошибку. При этом
`last_error` всё равно передаёт последнюю CRC/read/timeout ошибку, даже когда
старое корректное и ещё свежее значение доступно.

| Ситуация | enabled | bound | present | valid | fresh | `last_error` |
| --- | --- | --- | --- | --- | --- | --- |
| Канал отключён | 0 | сохраняется из CFG1 | 0 | 0 | 0 | `NONE` |
| Включён, ROM не назначен | 1 | 0 | 0 | 0 | 0 | `NONE` |
| ROM назначен, датчик отсутствует | 1 | 1 | 0 | 0 | 0 | `NOT_PRESENT` |
| Обнаружен, первого измерения ещё нет | 1 | 1 | 1 | 0 | 0 | `NONE` либо текущая ошибка |
| Корректное актуальное измерение | 1 | 1 | 1 | 1 | 1 | обычно `OK` |
| Корректное, но старое измерение | 1 | 1 | 1 | 1 | 0 | последний статус устройства |
| Ошибка CRC/read после прошлого good value | 1 | 1 | 1 | 1 | зависит от возраста | причина ошибки |
| Ошибка без прошлого good value | 1 | 1 | 1 | 0 | 0 | причина ошибки |

При временном исчезновении датчика `present`, `valid` и `fresh` становятся
ложными: старая температура не должна телеметрироваться как значение
отсутствующего датчика. После повторного discovery сначала появляются
`present=1, valid=0`; valid/fresh становятся истиной только после следующего
корректного scratchpad read. Нулевая и отрицательная температуры остаются
обычными допустимыми значениями и никогда не служат sentinel.

Заменённый ROM появляется в снимке только после успешного commit: draft не
является источником телеметрии. До commit снимок продолжает показывать старую
committed-привязку; сразу после commit новая ROM-привязка не наследует
температуру прежней.

## Предлагаемая модель и API

Рекомендуется добавить отдельные `telemetry_snapshot.h/.c`, не зависящие от
USART6, Nextion, HAL, PowerShell, Galileo Server или encoder. Целевой API:

```c
enum { TL_TELEMETRY_SNAPSHOT_VERSION = 1U };

typedef struct {
    uint8_t logical_index;              /* 0..9 */
    bool enabled;
    bool bound;
    bool present;
    bool valid;
    bool fresh;
    int16_t temperature_x100;           /* meaningful only when valid */
    uint32_t measurement_timestamp_ms;  /* meaningful only when valid */
    TlDs18b20Status last_error;
} TlTelemetryChannel;

typedef struct {
    uint16_t format_version;
    uint8_t channel_count;
    uint8_t reserved;
    uint32_t captured_at_ms;
    TlTelemetryChannel channels[TL_LOGICAL_CHANNEL_COUNT];
} TlTelemetrySnapshot;

bool tl_telemetry_snapshot_capture(TlTelemetrySnapshot *snapshot,
                                   const TlChannelModel *model,
                                   uint32_t now_ms);
const TlTelemetryChannel *tl_telemetry_snapshot_channel(
    const TlTelemetrySnapshot *snapshot, uint8_t logical_index);
bool tl_telemetry_channel_has_temperature(const TlTelemetryChannel *channel);
```

`tl_telemetry_snapshot_capture()` копирует фиксированные значения из
`committed` и `measurement`, заново вычисляет fresh через unsigned-разность
`now_ms - measurement_timestamp_ms` и записывает `captured_at_ms`. Снимок —
value-object; дальнейшие discovery, изменения измерений и draft не изменяют
уже созданный экземпляр. Указатель из функции `channel()` является const и
принадлежит самому снимку, а не внутренней модели.

ROM не включается: телеметрическая идентичность — постоянный logical index,
а ROM уже служит внутренней привязкой и не нужен для первого формата полезных
данных. Добавлять 8 B на канал имеет смысл только после аудита server contract
Stage 4C, если ROM понадобится именно для диагностики или протокола. Номер
generation CFG1 также исключён: действующая модель его не хранит, а для
корректного snapshot он не нужен. Его можно добавить позднее только вместе с
явным источником истины и конкретным потребителем.

## Температура и время

Внутренний формат рекомендуется сохранить как `int16_t temperature_x100`.
DS18B20 уже декодируется в сотые градуса с округлением из исходного шага
1/16 °C и валидируется в диапазоне `-5500..12500`. Формат поддерживает 0 °C,
отрицательные значения, занимает 2 B, не требует float и не предполагает
будущий wire-format Galileosky.

`HAL_GetTick()` поставляет 32-битное монотонное время в ms. Свежесть — это
возраст физического последнего успешного измерения, а не время формирования
снимка. Критерий совпадает с действующей моделью и HMI:

```c
fresh = valid && (uint32_t)(now_ms - measurement_timestamp_ms)
                     <= TL_CHANNEL_FRESHNESS_MS;
```

Unsigned-разность корректна при одном переполнении 32-битного счётчика.
RTC, UTC и новый timeout не требуются. Снимок должен содержать как timestamp,
так и `captured_at_ms`, чтобы потребитель мог вычислить age без доступа к HAL.

## Согласованность и контексты выполнения

Все владельцы измерений и `TlChannelModel` обновляются из main-loop; USART1
IRQ только принимает байты и не изменяет модель каналов. Поэтому snapshot
следует создавать только из main-loop после
`tl_channel_refresh_measurements()`. Критическая секция и запрет IRQ не нужны.
Будущий transport/encoder получает готовую копию, а не читает `TlChannelModel`
напрямую. Если в будущем источник будет обновляться из IRQ, это решение нужно
будет пересмотреть отдельно.

## Оценка ресурсов

Для ARM GCC типичный `TlTelemetryChannel` занимает 16 B: шесть байтов
индекса/флагов с выравниванием, 2 B температуры, 4 B timestamp и 4 B enum.
Заголовок снимка занимает 8 B, итого ориентировочно **168 B** для десяти
каналов. Capture пишет непосредственно в переданный буфер и не требует heap,
Flash, блокировок или второго полного рабочего буфера. Точный `sizeof` должен
быть закреплён host-тестом/compile-time assertion на этапе реализации, а не
рассматриваться как wire-format.

## План host-тестов Stage 4B

1. Инициализация: все 10 индексов, включённые и непривязанные каналы.
2. Независимость 10 каналов и неизменность уже созданного snapshot.
3. Disabled с сохранённой binding, enabled/unbound, bound/absent.
4. Present без первого good measurement, success, 0 °C, отрицательная и
   граничные температуры `-55.00` и `125.00` °C.
5. Устаревание ровно на 3000 ms и на 3001 ms, включая wrap `uint32_t`.
6. Scratchpad CRC, bus error, conversion timeout и out-of-range: с прошлым
   good value и без него; проверка `last_error`.
7. Исчезновение и повторное обнаружение датчика: old value не используется,
   новая температура появляется только после good read.
8. ROM replacement: snapshot до commit использует committed ROM, после commit
   не переносит старое значение на новую binding.
9. Draft против committed, null/invalid arguments и отсутствие всех датчиков.
10. Проверка `format_version`, `channel_count`, `captured_at_ms`, размера и
    отсутствия зависимости от HAL/USART6/Nextion.

## Предлагаемое разбиение реализации

1. **4B.1:** `telemetry_snapshot.[ch]`, host unit test и подключение только к
   host CMake; без app integration.
2. **4B.2:** main-loop создаёт snapshot после refresh и передаёт его будущему
   потребителю через узкий API; проверка normal/diagnostic ARM builds.
3. **4B.3:** API read-only для будущего encoder и regression на committed/draft;
   без передачи по USART6.
4. **4B-C0:** документация, CTest, ARM builds и локальная контрольная точка Git.

Stage 4C начинается отдельным аудитом Galileo Server и контрактом бинарных
Galileosky/MODBUS-тегов. Stage 4D добавит delivery/ACK/retry, Stage 4E —
индикацию подтверждения доставки на Nextion. Подтверждение протокола не должно
интерпретироваться как гарантия записи в PostgreSQL.

## Открытые вопросы

- Нужны ли ROM и generation CFG1 в серверной диагностике — определить только
  по контракту Stage 4C.
- Следует ли `last_error=OK` передавать при valid/fresh либо нормализовать в
  `NONE` — encoder может решить это позднее без изменения snapshot semantics.
- Нужно ли будущему transport хранить последний отправленный snapshot — это
  ответственность Stage 4D, не Stage 4B.

## Результат реализации Stage 4B.1

Stage 4B.1 реализован без интеграции в `app.c` и без какой-либо передачи по
USART6. Добавлены `telemetry_snapshot.h/.c` с API:

```c
void tl_telemetry_snapshot_capture(TlTelemetrySnapshot *snapshot,
                                   const TlChannelModel *model,
                                   uint32_t captured_at_ms);
const TlTelemetryChannel *tl_telemetry_snapshot_channel(
    const TlTelemetrySnapshot *snapshot, uint8_t logical_index);
bool tl_telemetry_channel_has_temperature(const TlTelemetryChannel *channel);
```

`TlTelemetryChannel` фактически содержит `logical_index`, флаги `enabled`,
`bound`, `present`, `valid`, `fresh`, температуру в `x100`, timestamp
последнего измерения и `last_error`. `TlTelemetrySnapshot` содержит версию 1,
время захвата и ровно десять каналов. Поля температуры и timestamp равны нулю
для невалидного канала; их нельзя использовать без предварительной проверки
`valid`.

### Защита после изменения ROM-binding

Аудит обнаружил, что до следующего `tl_channel_refresh_measurements()` после
`tl_channel_apply_draft()` ранее измеренная температура могла оставаться в
`TlChannelModel.measurement[]`, хотя committed ROM уже заменён. Это не
маскируется в snapshot. Вместо этого `tl_channel_apply_draft()` теперь
синхронно очищает measurement соответствующего канала при initial assign,
replace или remove binding. Тем самым старое измерение не может быть выдано
как измерение нового ROM. Сам драйвер DS18B20 и поиск устройств не менялись.

Отключение/включение без изменения ROM не очищает measurement: значение всё
ещё принадлежит тому же датчику. Снимок для выключенного или непривязанного
канала всё равно публикует `valid=false` и `fresh=false`.

### Проверки Stage 4B.1

Добавлен `telemetry_snapshot_test`, покрывающий все десять каналов, все
выключенные каналы, непривязанный и отсутствующий датчик, присутствующий
датчик без корректного измерения, 0 C, отрицательную и
граничные температуры, freshness `2999/3000/3001 ms`, переполнение времени,
conversion in progress, ошибку после прошлого good read, исчезновение и
повторное обнаружение, replace/remove ROM, draft против committed,
неизменность модели и независимость ранее созданного снимка.

Обычный и диагностический host CTest: **15/15** успешно в каждом варианте.
Проверка размера отдельной ARM-компиляцией дала `sizeof(TlTelemetryChannel) =
16 B` и `sizeof(TlTelemetrySnapshot) = 168 B`.

Обычная ARM-сборка (`TL_ENABLE_FLASH_DIAGNOSTICS=OFF`, оба RS-485 test-mode
выключены): Flash `57 332 B` (`text + data`), RAM `10 056 B` (`data + bss`),
BIN `57 344 B`, SHA-256
`7C92C1572FF86A84D874469E06162D7E1C9BAF3011203F9132A90B5A4FEDAB3F`.

Диагностическая ARM-сборка (`TL_ENABLE_FLASH_DIAGNOSTICS=ON`): Flash
`68 124 B`, RAM `10 792 B`, BIN `68 136 B`, SHA-256
`CD9C3440A0D31B078AF62EB294A523112FA8BE8D0CF48AB6C47B4351D6A08D4E`.

Обе ARM-сборки прошли проверку linker map: область приложения заканчивается
до `0x08040000`; sectors 6–7 (`0x08040000..0x0807FFFF`) по-прежнему
зарезервированы под CFG1. Встроенный TelemetrySnapshot ещё не вызывается
прошивкой, поэтому он не меняет периодичность main-loop и не создаёт копий
снимка в RAM. Никакая собранная прошивка не устанавливалась на Nucleo.

Следующий возможный шаг — Stage 4B.2: создать владеющий снимком объект в
main-loop сразу после обновления модели, не добавляя кодировщик или RS-485
передачу.

## Результат интеграции Stage 4B.2

### Владелец и read-only доступ

Приложению принадлежит один статический `TlTelemetrySnapshotStore`. Он
содержит текущий `TlTelemetrySnapshot`, момент следующего захвата и флаг
готовности; размер static RAM-store — **176 B**. Указателей на
`TlChannelModel` в нём нет. Для будущего read-only потребителя добавлен
`tl_app_telemetry_snapshot()`, возвращающий `const TlTelemetrySnapshot *`
либо `NULL` до инициализации. Его не вызывают обработчики IRQ.

### Первичное формирование и место в main-loop

Store инициализируется после восстановления CFG1 в `TlChannelModel` и после
создания сервиса DS18B20. Первый capture выполняется сразу: он корректно
публикует committed-конфигурацию, даже если первый good read ещё не получен.
Поэтому `captured_at_ms == 0` остаётся допустимым значением, а признаком
готовности служит отдельный флаг store.

В `tl_app_poll()` capture расположен после:

1. обслуживаний диагностических запросов и DS18B20;
2. `tl_channel_refresh_measurements()`;
3. polling Nextion;
4. возможного завершения нормального committed COMMIT.

Следовательно, снимок не формируется в середине изменения модели. Ни HMI, ни
RS-485 не являются его входом; новых RS-485 TX-сообщений не создано.

### Политика обновления

`TlTelemetrySnapshotStore` захватывает снимок сразу один раз при
инициализации, затем не чаще одного раза в **250 ms**. Проверка дедлайна
выполнена unsigned-разностью `uint32_t`, поэтому корректна при одном
переполнении монотонного таймера. В устойчивом main-loop store выполняет
только проверку времени; копирование 168 B происходит максимум четыре раза в
секунду. При условии, что main-loop действительно вызывается не реже этого
периода, задержка публикации нового измерения, committed изменения и перехода
fresh→stale составляет **не более 250 ms**. Блокирующая операция main-loop
увеличивает фактическую задержку на время блокировки. Нового таймера и
блокировки IRQ не добавлено.

### Draft и committed

Интеграционный host-тест подтверждает следующее:

- replace/remove в draft не меняют опубликованный committed snapshot;
- CANCEL сохраняет старую committed температуру;
- APPLY новой привязки использует защиту Stage 4B.1 и публикует новый канал
  без старой температуры;
- отсутствие датчика, повторное обнаружение, disable/enable и новый good read
  корректно отражаются при очередном capture.

### Тесты и сборки Stage 4B.2

Добавлен `telemetry_snapshot_store_test`. Обычный и диагностический Host CTest
теперь проходят по **16/16**. Новый тест использует фиктивное время и модель
каналов; он проверяет initial snapshot, отсутствие лишнего capture до
дедлайна, обновления измерения, conversion-in-progress, stale/fresh,
draft/cancel/apply, replace ROM, отсутствие/возврат датчика,
disable/enable, независимость исходной модели и wrap `uint32_t`.

Обычная ARM-сборка (`TL_ENABLE_FLASH_DIAGNOSTICS=OFF`, оба RS-485 test-mode
выключены): Flash `57 852 B`, RAM `10 232 B`, BIN `57 864 B`, SHA-256
`A8C3138A3F16B2B6310C62BF06F0A16F9FC0DC424B7E7B2C42FA4A08A697AEB5`.
Относительно Stage 4B.1: Flash/BIN `+520 B`, RAM `+176 B`.

Диагностическая ARM-сборка (`TL_ENABLE_FLASH_DIAGNOSTICS=ON`): Flash
`68 640 B`, RAM `10 968 B`, BIN `68 652 B`, SHA-256
`6F92ED5A55176CD49B3E5D7374C9F6D938EECC61E7B88FB3F7CEE8FC1CAF54D7`.
Относительно Stage 4B.1: Flash/BIN `+516 B`, RAM `+176 B`.

Обычный BIN заканчивается перед `0x0800E208`, то есть помещается в sectors
0–3. Диагностический BIN превышает 64 KiB и не может устанавливаться обычной
безопасной процедурой. Linker map обеих сборок подтверждает резервирование
sectors 6–7, начиная с `0x08040000`. Никакой BIN на Nucleo не устанавливался.

Stage 4B.3 может использовать `tl_app_telemetry_snapshot()` как единый
read-only источник для будущего encoder API, не получая доступ к модели
каналов или к RS-485 transport.

## Результат Stage 4B.3 — окончательный read-only API

Для будущего encoder принят copy-out API:

```c
bool tl_app_telemetry_snapshot_copy(TlTelemetrySnapshot *out_snapshot);
```

Он возвращает `true` только для готового snapshot и ненулевого output pointer.
Функция копирует ровно уже опубликованный снимок, не запускает capture, не
изменяет `captured_at_ms`, не читает `TlChannelModel` и не обращается к
DS18B20, HAL, Nextion, USART6 или Flash. При `false` память output не
изменяется. Никакой дополнительной постоянной копии в RAM не добавлено:
независимая копия принадлежит вызывающему коду.

`tl_app_telemetry_snapshot()` сохранён как zero-copy view для немедленного
синхронного чтения из main-loop. Это не владеющий указатель: его нельзя
сохранять после следующего `tl_app_poll()`, который может обновить store.
Будущий encoder должен пользоваться copy-out API. Оба API не предназначены
для IRQ или другого потока: текущая архитектура однопоточна, mutex и запрет
IRQ намеренно не вводились.

Новый `telemetry_snapshot_api_test` использует настоящий store и реальные
типы модели. Он проверяет отказ до первого capture и для `NULL`, успешное
копирование, все десять индексов, 0 C и отрицательную температуру, timestamp,
`last_error`, отсутствие нового capture при copy-out, неизменность модели,
draft без APPLY, независимость первой копии от последующего update и защиту
после committed ROM replace.

Обычный и диагностический Host CTest проходят по **17/17**. Обе ARM-сборки
прошли без новых предупреждений проекта; стандартные предупреждения
vendor HAL/newlib о stub system calls не относятся к Stage 4B.3.

Размеры не изменились относительно Stage 4B.2: обычный BIN `57 864 B`,
SHA-256 `A8C3138A3F16B2B6310C62BF06F0A16F9FC0DC424B7E7B2C42FA4A08A697AEB5`,
Flash/RAM `57 852/10 232 B`; диагностический BIN `68 652 B`, SHA-256
`6F92ED5A55176CD49B3E5D7374C9F6D938EECC61E7B88FB3F7CEE8FC1CAF54D7`,
Flash/RAM `68 640/10 968 B`. Пока нет потребителя copy-out в ARM image,
`--gc-sections` вправе удалить его машинный код; это не меняет API и не
служит основанием для `volatile` или искусственного удержания функции.

Обычная сборка остаётся внутри sectors 0–3, а sectors 6–7 зарезервированы
linker map под CFG1. Никакой BIN не устанавливался. Stage 4B завершён
программно и готов к контрольной фиксации 4B-C0; Stage 4C по-прежнему требует
отдельного аудита и согласования контракта Galileo Server.
