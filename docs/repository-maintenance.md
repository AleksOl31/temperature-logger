# MAINT-01 — состояние репозитория Firmware

Дата инвентаризации: 7 декабря 2026 г.  Это документ аудита: он не меняет
прошивку, карту Flash, HMI-логику или аппаратный стенд.

## Граница репозитория и рабочее состояние

| Поле | Значение |
| --- | --- |
| Git root | `D:\firmware\temperature-logger` |
| Ветка / HEAD | `master` / `8466ff11bb213e3fc3fc76381cc2f0fb055b9423` |
| Отслеживаемые бинарные HMI/TFT/BIN | нет; они исключены `.gitignore` |
| Изменённые отслеживаемые файлы до MAINT-01 | 23 |
| Неотслеживаемые исходники, тесты, документация и сборки до MAINT-01 | присутствуют; не изменялись этим этапом |

В дереве уже имеются изменения Stage 4C/4C.5: модели RTC/UTC,
MeasurementCycle, Galileosky, тесты и пресеты. Их нельзя смешивать с
одним коммитом публикации HMI.

## Установленная и квалифицированная база

| Назначение | Файл | Размер | SHA-256 | Статус |
| --- | --- | ---: | --- | --- |
| Исторический G2-H Galileosky, 01.12.2026 | `build-g2a-arm-galileosky-test-os/temperature_logger.bin` | 37 772 B | `2C64D3D124B2FCB4FFF4A4467468D16E18DB4D3CBD1B7BFC63100C27AFE3281D` | KEEP: историческое доказательство |
| Установленная G2-H UX2, 02.12.2026 | `build/stage-ux2-q1-g2h-make/temperature_logger.bin` | 43 948 B | `48DB739442962421617508EFE5AA97CF894FAA57EE7C1705FD84E30758C7D5E2` | KEEP: квалифицированный образ |
| Закрывающий manifest UX2-R5 | `artifacts/stage-4c4-hmi-utc-ux2-r5-close/SHA256SUMS.txt` | — | — | KEEP |
| Квалифицированный R5 TFT (доказательная копия) | `artifacts/stage-4c4-hmi-utc-ux2-cp6-r4-f1/temp-rec-utc-setup-ux2-r5.tft` | 1 521 448 B | `FC724BC284E72BE9709D8BB8CB7BA037D0F16E8E5E2D5EE61BFCFD76A1FDA37D` | KEEP |

Релизная пара Nextion опубликована в отдельном HMI-репозитории в
`hmi/temp-rec.HMI` и `hmi/temp-rec.tft`; её контрольные суммы приведены
в его `docs/repository-maintenance.md` и `hmi/README.md`.

## Сборки

Полный построчный реестр: `docs/build-inventory.md`. Сводка:

| Класс | Каталогов | Файлов | Размер | Решение |
| --- | ---: | ---: | ---: | --- |
| KEEP | 1 | 163 | 2 051 545 B | Не удалять: содержит установленный G2-H образ. |
| REGENERABLE | 30 | 9 766 | 139 400 690 B | Удаление возможно только отдельным заданием; результаты воспроизводимы preset-ами. |
| REVIEW | 1 | 19 304 | 273 525 268 B | Старый смешанный `build/`: сначала выделить исторические read-back и сервисные дампы. |

Неоптимизированные ARM-профили (`*-arm-normal`, `*-arm-debug`) —
разработческие результаты; они не являются кандидатом на прошивку,
если выходят за application boundary `0x08010000`. Профили `*-os` и
`*-setup-os` связаны с ARM `-Os`; их бинарные результаты также
регенерируемы из исходников и CMake presets. Настоящий установленный
Оба G2-H BIN сохранены выше как исключения: первоначальный Galileosky и
заменивший его совмещённый UX2.

MAINT-02B подтвердил совмещённый UX2 независимым Flash read-back 64 KiB:
первые 43 948 B совпали с BIN, а хвост application-области был `FF`.
Изолированная контрольная сборка с GNU Arm 12.3.1, MinGW Makefiles и
MinSizeRel (`-Os`) также побайтно совпала по BIN, ELF и map. Эта
квалификация относится к конкретной G2-H UX2 конфигурации, а не к
произвольной будущей конфигурации Firmware.

## Артефакты испытаний

| Группа | Каталогов | Файлов | Размер | Решение |
| --- | ---: | ---: | ---: | --- |
| Stage 3 | 23 | 310 | 20 683 178 B | HISTORY/KEEP: содержат Flash backup, read-back и протоколы. |
| Stage 4 | 84 | 1 074 | 437 650 019 B | HISTORY/KEEP: квалификация RS-485, RTC, HMI и Galileosky. |
| Иные/пустые записи | 1 | 0 | 0 B | REVIEW: не удалять, выяснить происхождение отдельно. |

Ключевые доказательства: `stage-4c4-hmi-utc-ux2-cp6-r4-f1` (UX2-R5),
`stage-4c4-hmi-utc-ux2-r5-close` (финальный manifest),
`stage-4c5-g2-h` и `stage-4c5-g2-h-com10` (G2-H и COM10→TCP).
Полный список HMI/TFT-копий, включая рабочие и baseline-файлы, приведён
в `docs/hmi-tft-artifacts-inventory.md`.

## Предлагаемое разбиение будущих коммитов

1. `feat(rtc): add UTC trust, anchor and calendar services` — только
   исходники RTC/UTC и необходимые CMake-изменения.
2. `feat(telemetry): add measurement cycle and Galileosky delivery` —
   только основной код Telemetry/Galileosky, host- и ARM-тесты.
3. `build(arm): formalize -Os application boundary checks` — presets,
   map/Flash checks и относящиеся документы.
4. `docs(qualification): record Stage 4C evidence` — только manifests,
   отчёты и документация; не включать временные `build-*`.

Ни один коммит или push этим этапом не выполнен.

## Консервативная уборка после отдельного согласования

Безопасный первый кандидат — 30 каталогов `REGENERABLE` общей величиной
139 400 690 B, но только после независимой проверки, что их результаты
не единственный носитель аппаратного доказательства. Каталог `build/`
объёмом 273 525 268 B и все `artifacts/` требуют разборки/архивирования;
автоматическое удаление не рекомендуется.
