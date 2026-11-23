# Регистратор температур STM32F446RE

Прошивка для Nucleo-F446RE: до десяти логических каналов DS18B20, Nextion по
USART1, энергонезависимая конфигурация CFG1 и транспорт USART6/MAX3485 для
будущей телеметрии. Измерения, ROM-binding и восстановление CFG1 реализованы и
проверены на стенде. Galileosky-пакеты и передача телеметрии пока не реализованы:
они будут добавляться отдельным этапом поверх уже проверенного байтового
RS-485-транспорта.

## Среда

Основная IDE — Visual Studio Code. STM32CubeMX хранит конфигурацию в
`temperature-logger.ioc` и генерирует HAL-каркас. STM32CubeIDE не нужен для сборки:
из него используются только установленные GNU Tools for STM32, GDB и ST-LINK server.

```powershell
cmake --preset host-debug
cmake --build --preset host-debug
ctest --preset host-debug

cmake --preset nucleo-debug
cmake --build --preset nucleo-debug
```

`nucleo-debug` выдаёт ELF, HEX, BIN и отчёт `arm-none-eabi-size`. Для аппаратной
отладки установлено расширение Cortex-Debug. Перед запуском конфигурации
`Nucleo-F446RE (ST-LINK)` в VS Code задать `ARM_NONE_EABI_GDB` и
`STM32_STLINK_GDB_SERVER` как пути к установленным GDB и ST-LINK GDB server.

TIM2 предоставляет независимый от прикладного кода интерфейс
`tl_microseconds_now()` / `tl_microseconds_elapsed()` для будущего 1-Wire. Счётчик
имеет разрешение 1 мкс и переполняется примерно раз в 71 минуту 35 секунд.

На Stage 2A добавлен независимый сервис 1-Wire/DS18B20 для десяти физических
датчиков. Его описание, диагностика и план аппаратной проверки находятся в
`docs/stage-2a-ds18b20.md`. ROM ID пока не привязываются к логическим каналам.

Структура: `Src`/`Inc` — генерируемый CubeMX HAL-каркас, `Drivers` — локальная копия
STM32Cube F4, `App` — тестируемая логика, `tests/host` — host-тесты, `docs` —
аппаратные решения, `.vscode` — переносимые настройки VS Code.

Текущее состояние транспорта USART6/MAX3485, его интерфейс и результаты
аппаратных испытаний описаны в `docs/stage-4a-rs485-transport.md`. Штатная
прошивка инициализирует транспорт как пассивный приёмник; она не создаёт
тестовые, Modbus RTU или Galileosky-кадры самостоятельно.

Stage 4B добавляет внутренний read-only `TelemetrySnapshot` десяти логических
каналов: только committed-конфигурация, valid/fresh и безопасное copy-out API
для будущего encoder. Снимок пока не передаётся и не отображается; подробности
и результаты проверок приведены в `docs/stage-4b-telemetry-snapshot.md`.
