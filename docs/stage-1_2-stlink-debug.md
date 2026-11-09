# Stage 1.2 — восстановление ST-LINK и VS Code

После Stage 1.1 Windows продолжала видеть композитное устройство ST-LINK, однако
`STM32_Programmer_CLI -l` зависал без вывода, а GDB Server сообщал USB communication
error. Конфликтующих процессов GDB, ST-LINK GDB Server, OpenOCD или CubeProgrammer
не было. После физического переподключения USB Windows определяет `ST-Link Debug`,
VCP COM11 и Mass Storage как `Started`; CubeProgrammer устойчиво находит Nucleo-F446RE
со ST-LINK SN `0672FF575251717867225719`.

Причина рассматривается как временный сбой USB/ST-LINK транспорта. Переустановка
драйвера и обновление прошивки ST-LINK не выполнялись. Драйвер отладки — `oem65.inf`.

## VS Code

Проверены три последовательных сеанса конфигурации `Nucleo-F446RE (ST-LINK)`:

1. Cortex-Debug запустил ST-LINK GDB Server и GNU GDB.
2. Символы `temperature_logger.elf` загружены.
3. Каждая сессия выполнила System reset и остановилась в `main`.
4. В каждой сессии breakpoint в строке вызова `tl_app_poll()` (`Src/main.c:109`)
   сработал; после Continue сеанс завершался штатно с `exit-code: 0`.
5. В VS Code доступны scopes Variables, Registers, Call Stack и Breakpoints.

Ни Flash, ни UART, ни RS-485 не изменялись в Stage 1.2. PB4/PB5 и TIM2 повторно
не измерялись физическими приборами: их подтверждение остаётся регистровым, из
Stage 1.1. После каждого debugger reset прошивка вновь достигает точки вызова
`tl_app_poll()`.

Исходный образ Stage 1.1 остался в Flash. В Stage 1.2 добавлено включение OverDrive
для корректного режима 180 МГц, но новый образ в плату не записывался: его аппаратная
проверка требует отдельного разрешения на прошивку.

## IntelliSense

В `.vscode/settings.json` добавлен `ms-vscode.cmake-tools` как configuration provider.
После выбора `nucleo-debug` CMake Tools передаёт C/C++ фактические include paths,
определения и параметры ARM GCC; `host-debug` остаётся отдельной конфигурацией.
