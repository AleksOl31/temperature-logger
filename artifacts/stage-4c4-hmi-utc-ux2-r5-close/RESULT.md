# TL Stage 4C.4-HMI-UTC-UX2-R5-CLOSE — фиксация квалифицированной версии

## Итог

**UX2-R5 квалифицирована: SOFTWARE PASS и HARDWARE PASS для целевого
календарного сценария SETCAL.** Закрывающий этап был полностью офлайн:
COM6/COM10, Flash, Reset, GDB, запись RTC/BKP, CFG1 и Git commit/push не
выполнялись.

## Сводка испытаний

| Проверка | SOFTWARE | HARDWARE | Основание |
| --- | --- | --- | --- |
| Календарный черновик не перезаписывается фоновым UTC | PASS | PASS | `CP4-R2-RETEST`: ручные минута, день и час сохранились через snapshot и границу минуты; Cancel вернул данные STM32. |
| ARM / nonce / Cancel | PASS | PASS | `CP5-R3-FINAL`: получен nonce, Cancel очистил ARMED/nonce; 40 с наблюдения без возврата состояния. |
| RTC/BKP после исторического SETCAL | NOT TESTED | PASS | `CP6-R4-READONLY`: marker, epoch и CRC metadata согласованы, RTC продолжал ход; UI завершения R4 в этом испытании не проверялся. |
| Конечный автомат R5: успех, ошибка, timeout | PASS | NOT TESTED | `validate_utc_ux2_r5.py` проверяет success/error/timeout event-order. На аппаратуре подтверждён путь успеха; искусственная adapter/BKP-ошибка не вводилась. |
| R5: `ARM → SETCAL → TRUSTED` | PASS | PASS | `RETEST-R5-FINAL`: один новый ARM и один SETCAL, далее `TRUSTED / UTC trusted` сохранился после следующего обновления. |
| Промежуточный `VERIFYING / RTC written` | PASS | NOT TESTED | Состояние проверено офлайн; на стенде переход завершился между двумя наблюдениями. |
| Независимая точная синхронизация UTC | NOT TESTED | NOT TESTED | В данный этап не входит. |

## Квалифицированные артефакты

| Назначение | Файл / источник | Размер | SHA-256 |
| --- | --- | ---: | --- |
| Канонический HMI UX2-R5 | `D:\Мои документы\ChatGPT\Регистратор температур\temp-rec-utc-setup-ux2-r5.HMI` | 11 795 394 B | `229B9BD7ABBB02D7A5C7A8C776B0DFF79E1F62285357478BAB0077A429CCE3C9` |
| Квалифицированный TFT UX2-R5 | `artifacts/stage-4c4-hmi-utc-ux2-cp6-r4-f1/temp-rec-utc-setup-ux2-r5.tft` | 1 521 448 B | `FC724BC284E72BE9709D8BB8CB7BA037D0F16E8E5E2D5EE61BFCFD76A1FDA37D` |
| Исторический G2-H Galileosky, 01.12.2026 | `build-g2a-arm-galileosky-test-os/temperature_logger.bin` | 37 772 B | `2C64D3D124B2FCB4FFF4A4467468D16E18DB4D3CBD1B7BFC63100C27AFE3281D` |
| Установленная G2-H UX2, 02.12.2026 | `build/stage-ux2-q1-g2h-make/temperature_logger.bin` | 43 948 B | `48DB739442962421617508EFE5AA97CF894FAA57EE7C1705FD84E30758C7D5E2` |

### Датированное уточнение идентификации Firmware — MAINT-02B, 07.12.2026

01.12.2026 был установлен первоначальный G2-H Galileosky: Galileosky TX
включён, UTC Setup выключен. 02.12.2026 он был заменён совмещённой G2-H UX2
Firmware: Galileosky TX и UTC Setup включены. Независимый Flash read-back
64 KiB application-области подтвердил совпадение первых 43 948 B с целевым
UX2 BIN, а хвост `0x0800ABAC..0x0800FFFF` был `FF`. Последующие испытания
`ARM → SETCAL → TRUSTED` проходили на этой совмещённой Firmware; новых Flash
операций после её установки не было.

Контрольные суммы исходного генератора, R5 event-test и файлов сборочной
политики перечислены в `SHA256SUMS.txt` данного каталога.

## Итоговое поведение

- Страница календаря заполняется текущим RTC UTC STM32; пользователь меняет
  год, месяц, день, час и минуту в локальном черновике.
- Периодические snapshot STM32 не заменяют черновик до явных «Отмена» или
  «Обновить поля».
- «Сохранить UTC» выполняет `UTC,ARM`, ожидает одноразовый nonce, затем
  допускает единственный `UTC,SETCAL` в 30-секундном окне.
- Cancel очищает локальную авторизацию и возвращает текущие данные STM32;
  старые ARMED/nonce не возвращаются.
- R5 ожидает завершённую публикацию STM32 по `utcseq`: показывает
  `VERIFYING / RTC written` как промежуточное состояние, `TRUSTED / UTC trusted`
  как успех, фактический текст `utcinfo` при ошибке и timeout без автоповтора.
- На главной странице и странице часов отображается `TRUSTED`, когда RTC
  имеет валидную metadata.

## Ограничения и известные вопросы

1. `UTC,SETCAL` получает минуты из календарного UX, поэтому секунды всегда
   устанавливаются в `00`. Последний квалификационный SETCAL сдвинул время
   примерно на 47 секунд; точная синхронизация не выполнялась.
2. Точность и дрейф LSE не измерялись. Для этого нужен отдельный длительный
   тест с независимым UTC-эталоном, без новых SET/SETCAL между точками.
3. Аппаратно не инжектировались ошибки adapter/BKP и не захвачен короткий
   промежуточный экран `VERIFYING`; оба поведения покрыты программной
   event-order квалификацией.
4. Исторический CP5-R3 FAIL Cancel не воспроизведён и остаётся без доказанной
   причины, но эксплуатационный R3 и R5 контрольные сценарии прошли.

## Состояние Git и рекомендуемая фиксация

Оба рабочих дерева уже содержат накопленные незакоммиченные изменения
предыдущих этапов. В Firmware обнаружены 23 отслеживаемых изменённых файла,
неотслеживаемые модули RTC/UTC/MeasurementCycle/Galileosky, тесты, документы
и каталоги сборки. В HMI отслеживаются `temp-rec.HMI` и
`tools/build_project.py`, а R5 и более ранние варианты HMI/source/tests
находятся среди неотслеживаемых. Этот закрывающий этап не менял их.

Рекомендуемое разбиение, после отдельного ревью diff и до любого commit:

1. `feat(rtc): add RTC trust, UTC anchor and authorized calendar setup` —
   только RTC/UTC core, связанные public headers и unit-тесты.
2. `feat(nextion): present UTC calendar and protect snapshot drafts` —
   STM32 Nextion presentation/parser, HMI generator, `src-utc-setup-ux2-r5`
   и `validate_utc_ux2_r5.py`.
3. `feat(telemetry): add measurement-cycle metadata and Galileosky delivery` —
   DeviceIdentity, Telemetry/MeasurementCycle, Galileosky и их host-тесты.
4. `build(stm32): enforce -Os application boundary` — CMake presets,
   flash-map check и относящиеся к ним настройки проекта.
5. `docs(qualification): record Stage 4C UTC UX2-R5 evidence` — только
   отчёты, manifests и документы; бинарные HMI/TFT включать только если
   репозиторий уже применяет согласованную политику хранения крупных файлов
   (например, существующий Git LFS), а не настраивать её автоматически.

Временные build-каталоги, прежние Q/R HMI-варианты, диагностические working-
копии, логи и экспериментальные артефакты не включать в эти коммиты без
отдельной инвентаризации. Git commit/push не выполнялись.
