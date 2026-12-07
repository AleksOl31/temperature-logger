# MAINT-02 — план консолидации Git

Дата: 7 декабря 2026 г. Этот документ подготовлен офлайн. Он не добавляет
файлы в индекс и не выполняет commit, push, сборку, Flash или аппаратные
действия.

## 1. Состояние до фиксации

| Репозиторий | Ветка | HEAD | Индекс | Рабочее дерево |
| --- | --- | --- | --- | --- |
| Firmware | `master` | `b3c1518` | пуст | F1 зафиксирован; остаются документация F2 и build-каталоги |
| Nextion | `master` | `8f1b5f7a267247c90d07297aa4f81262c5491017` | пуст | изменены `temp-rec.HMI`, `tools/build_project.py`; много новых Q/R-вариантов, исходников и тестов |

Ниже указаны лишь планируемые пути. Остальные существующие изменения не
получают неявного разрешения на попадание в commit.

## 2. Квалифицированная база

| Артефакт | Расположение | SHA-256 |
| --- | --- | --- |
| UX2-R5 HMI | `D:\Мои документы\ChatGPT\Регистратор температур\hmi\temp-rec.HMI` | `229B9BD7ABBB02D7A5C7A8C776B0DFF79E1F62285357478BAB0077A429CCE3C9` |
| UX2-R5 TFT | `D:\Мои документы\ChatGPT\Регистратор температур\hmi\temp-rec.tft` | `FC724BC284E72BE9709D8BB8CB7BA037D0F16E8E5E2D5EE61BFCFD76A1FDA37D` |
| Исторический G2-H Galileosky, 01.12.2026 | `build-g2a-arm-galileosky-test-os/temperature_logger.bin` | `2C64D3D124B2FCB4FFF4A4467468D16E18DB4D3CBD1B7BFC63100C27AFE3281D` |
| Установленный G2-H UX2, 02.12.2026 | `build/stage-ux2-q1-g2h-make/temperature_logger.bin` | `48DB739442962421617508EFE5AA97CF894FAA57EE7C1705FD84E30758C7D5E2` |

UX2-R5 имеет SOFTWARE PASS и HARDWARE PASS: черновик календаря, ARM/nonce,
Cancel, SETCAL и RTC/BKP `TRUSTED` подтверждены. SETCAL устанавливает
секунды в `00`; точная независимая синхронизация UTC остаётся вне объёма.

## 3. Что можно и нельзя считать воспроизводимым

Первоначальный G2-H cache относится только к Galileosky-варианту без UTC
Setup. Совмещённый G2-H UX2 cache `build/stage-ux2-q1-g2h-make/CMakeCache.txt`
фиксирует MinSizeRel (`-Os`), GNU Arm 12.3.1, MinGW Makefiles, Galileosky TX
ON, UTC Setup ON, пустой terminal ID, а observe/bootstrap/test modes — OFF.

MAINT-02B/CP2 изолированно пересобрал текущие исходники с теми же
эффективными параметрами. BIN, ELF и map побайтно совпали с квалифицированной
G2-H UX2 сборкой; BIN имеет SHA-256
`48DB739442962421617508EFE5AA97CF894FAA57EE7C1705FD84E30758C7D5E2`.
Независимый Flash read-back от 02.12.2026 подтвердил тот же образ на MCU.
Это не распространяет аппаратную квалификацию на произвольные будущие
изменения конфигурации или исходников.

Проверенные хэши текущего HMI-генератора и R5 event-test совпадают с
закрывающим manifest: `tools/build_project.py` —
`23882FC9A445A8529D2D61B7A9DFC135820219E893E676DCD23E51850011FB3F`,
`tests/validate_utc_ux2_r5.py` —
`26744CCBE7F2EF2B7C84B0BC33F7D80490C40BD0D9C115F6D97749199847E04D`.

## 4. План Nextion

### N1 — квалифицированный release-комплект

Сообщение: `feat(hmi): publish qualified UX2-R5 release`

Включить только:

- `.gitignore` — точечное исключение для `hmi/temp-rec.tft`;
- `hmi/temp-rec.HMI`;
- `hmi/temp-rec.tft`;
- `hmi/README.md`.

Результат: в Git появляется единственная явно обозначенная пара UX2-R5.
Не включать корневой `temp-rec.HMI`, который является историческим,
изменённым tracked-файлом, и не включать `temp-rec-utc-setup-*.HMI`.

### N2 — документация организации

Сообщение: `docs(hmi): add UX2-R5 maintenance inventory`

Включить только:

- `docs/repository-maintenance.md`;
- `docs/hmi-tft-inventory.md`.

### N3 — исходники генерации R5, после отдельного review

Сообщение: `feat(hmi): add reproducible UX2-R5 calendar sources`

Кандидаты для отдельного review:

- `tools/build_project.py`;
- `src-utc-setup-ux2-r5/`;
- `tests/validate_utc_ux2_r5.py`.

Не включать этот commit автоматически вместе с N1/N2: необходимо сначала
сравнить генератор с содержимым `hmi/temp-rec.HMI` и подтвердить
детерминированность Nextion Editor. Корневой `temp-rec.HMI`, `--no-utc-vis`,
`artifacts/`, все `src-utc-setup-ux1/`, ранние `src-utc-setup-ux2-*` и
остальные Q/R HMI/TFT остаются вне плана.

## 5. План Firmware

### F1 — интегрированная проверенная функциональность Stage 4C/4C.5

Сообщение: `feat(firmware): add trusted UTC, telemetry cycle and Galileosky delivery`

Это один интеграционный commit: `App/src/app.c` и `CMakeLists.txt` объединяют
RTC/UTC, Calendar/SETCAL, MeasurementCycle и Galileosky, поэтому искусственно
разрезать их без hunk-review небезопасно.

Включить tracked-изменения:

- `App/include/app.h`, `App/include/ds18b20.h`,
  `App/include/nextion_protocol.h`, `App/include/nextion_stm32.h`,
  `App/include/telemetry_snapshot.h`, `App/include/telemetry_snapshot_store.h`;
- `App/src/app.c`, `App/src/ds18b20.c`, `App/src/nextion_protocol.c`,
  `App/src/nextion_stm32.c`, `App/src/telemetry_snapshot.c`,
  `App/src/telemetry_snapshot_store.c`;
- `Inc/main.h`, `Inc/stm32f4xx_hal_conf.h`, `Src/gpio.c`,
  `temperature-logger.ioc`;
- `CMakeLists.txt`, `CMakePresets.json`, `cmake/check_flash_map.cmake`;
- `tests/host/ds18b20_test.c`, `tests/host/nextion_protocol_test.c`,
  `tests/host/nextion_stm32_recovery_test.c`,
  `tests/host/telemetry_snapshot_store_test.c`.

Добавить новые модули и их tests:

- `App/include/device_identity.h`, `App/include/galileosky_delivery.h`,
  `App/include/galileosky_telemetry_encoder.h`, `App/include/measurement_cycle.h`;
- `App/include/rtc_adapter.h`, `App/include/rtc_commissioning.h`,
  `App/include/rtc_stm32.h`, `App/include/rtc_trust_core.h`,
  `App/include/utc_anchor.h`, `App/include/utc_arm_trace.h`,
  `App/include/utc_runtime.h`, `App/include/utc_service.h`,
  `App/include/utc_setup_session.h`, `App/include/utc_time_service.h`;
- соответствующие `App/src/*.c` для перечисленных 14 заголовков;
- `tests/arm/rtc_bootstrap_link_smoke.c`, `tests/arm/time_model_link_smoke.c`;
- `tests/host/device_identity_test.c`, `galileosky_delivery_test.c`,
  `galileosky_link_status_test.c`, `galileosky_server_compat.cpp`,
  `galileosky_telemetry_encoder_test.c`, `measurement_cycle_test.c`,
  `nextion_utc_calendar_presentation_test.c`, `rtc_adapter_test.c`,
  `rtc_commissioning_test.c`, `rtc_fake.c`, `rtc_fake.h`,
  `rtc_trust_core_test.c`, `utc_anchor_test.c`, `utc_arm_trace_test.c`,
  `utc_nextion_integration_test.c`, `utc_runtime_test.c`,
  `utc_setup_session_test.c`, `utc_time_service_test.c`.

Перед F1 нужен финальный review diff и запуск уже определённых host/ARM
проверок. Если отдельный review выявит незавершённый hunk, F1 следует
разделить именно по hunk, а не добавлять всё дерево.

### F2 — контракты, инвентаризация и R5 qualification

Сообщение: `docs(firmware): record G2-H UX2 qualification and repository maintenance`

Включить только:

- `docs/stage-4c-galileosky-contract.md`;
- `docs/stage-4c5-g1-packet-builder.md`;
- `docs/stage-4c5-g2-delivery.md`;
- `docs/repository-maintenance.md`;
- `docs/build-inventory.md`;
- `docs/hmi-tft-artifacts-inventory.md`;
- `docs/git-consolidation-plan.md`;
- принудительно, как малые текстовые manifests:
  `artifacts/stage-4c4-hmi-utc-ux2-r5-close/RESULT.md` и
  `artifacts/stage-4c4-hmi-utc-ux2-r5-close/SHA256SUMS.txt`.

Не включать BIN, ELF, TFT/HMI-копии, журналы UART, каталог `build/`,
другие `build-*` и остальные 108 каталогов artifacts.

## 6. .gitignore

Firmware `.gitignore` уже исключает CMake output, BIN/ELF/MAP и artifacts;
в этом этапе менять его не требуется. Nextion `.gitignore` дополнен ровно
двумя negation-правилами после `*.tft`:

```gitignore
!hmi/
!hmi/temp-rec.tft
```

Они не раскрывают исторические TFT и не скрывают релизный файл. Это изменение
входит только в N1. `.gitignore` не удаляет ранее отслеживаемые файлы.

## 7. Последовательность будущего разрешённого этапа

1. Ещё раз выполнить `git status --short` и независимую SHA-256 проверку
   двух файлов `hmi/`.
2. Добавить N1 только перечисленными путями, проверить `git diff --cached`,
   затем получить отдельное разрешение на commit.
3. Аналогично выполнить N2; N3 — только после review генератора и source tree.
4. Выполнить final review F1 и применимые test-профили, затем добавить F1
   строго перечисленными путями.
5. Добавить F2 с явным `git add -f` только для двух текстовых manifests.
6. После каждого commit сверять `git show --stat` и `git status --short`.
7. Push — отдельное разрешение после проверки всех локальных commit.

Нельзя применять `git add -A`, `git add .`, `git clean`, `git reset`,
`git stash`, `git rm` или перезаписывающий `git checkout`.

## 8. Команды, подготовленные для следующего этапа (не выполнены)

```powershell
# Nextion N1
Set-Location 'D:\Мои документы\ChatGPT\Регистратор температур'
git add -- .gitignore hmi/temp-rec.HMI hmi/temp-rec.tft hmi/README.md
git diff --cached -- .gitignore hmi/temp-rec.HMI hmi/temp-rec.tft hmi/README.md

# Nextion N2
git add -- docs/repository-maintenance.md docs/hmi-tft-inventory.md
git diff --cached -- docs/repository-maintenance.md docs/hmi-tft-inventory.md

# Firmware F2 (после отдельного разрешения; F1 требует полного path-review)
Set-Location 'D:\firmware\temperature-logger'
git add -- docs/stage-4c-galileosky-contract.md docs/stage-4c5-g1-packet-builder.md docs/stage-4c5-g2-delivery.md docs/repository-maintenance.md docs/build-inventory.md docs/hmi-tft-artifacts-inventory.md docs/git-consolidation-plan.md
git add -f -- artifacts/stage-4c4-hmi-utc-ux2-r5-close/RESULT.md artifacts/stage-4c4-hmi-utc-ux2-r5-close/SHA256SUMS.txt
git diff --cached --stat
```

## 9. Финальная безопасная проверка

На момент создания документа Git index обоих репозиториев пуст. Никакие
build-каталоги, historical HMI/TFT или hardware artifacts не добавлены,
не перемещены и не удалены. Никаких изменений Firmware/HMI-кода в MAINT-02
не делалось; единственное организационное изменение — узкое исключение
квалифицированного `hmi/temp-rec.tft` из глобального игнорирования.
