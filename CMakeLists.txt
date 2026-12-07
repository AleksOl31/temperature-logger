cmake_minimum_required(VERSION 3.24)
project(temperature_logger LANGUAGES C ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(TL_BUILD_FIRMWARE "Собрать прошивку STM32" OFF)
option(TL_ENABLE_NUCLEO_LD2 "Включить индикацию циклов DS18B20 на PA5/LD2" ON)
option(TL_ENABLE_FLASH_DIAGNOSTICS "Разрешить одноразовый Flash mailbox для стенда" OFF)
option(TL_ENABLE_RS485_TEST_MODE "Разрешить конечную серию кадров USART6 только в тестовом ARM-образе" OFF)
option(TL_ENABLE_RS485_H2_TEST_MODE "Разрешить тестовый двунаправленный протокол USART6 только в ARM-образе H2" OFF)
option(TL_ENABLE_GALILEOSKY_TX
  "Разрешить передачу Galileosky только в отдельном ARM hardware-test образе" OFF)
option(TL_TIME_MODEL_LINK_SMOKE "Принудительно включить чистые модули времени только для ARM link-smoke" OFF)
option(TL_ENABLE_UTC_RUNTIME_OBSERVE_ONLY
  "Подключить RTC observe-only lifecycle только в экспериментальном ARM-образе" OFF)
option(TL_ENABLE_UTC_SETUP_COMMISSIONING
  "Включить авторизованную установку UTC только в отдельном ARM-образе" OFF)
option(TL_RTC_BOOTSTRAP_LINK_SMOKE
  "Принудительно включить RTC bootstrap только для ARM link-smoke" OFF)
option(TL_ENABLE_RTC_BOOTSTRAP_COMMISSIONING
  "Включить физически подтверждаемый RTC commissioning только в специальном ARM-образе" OFF)
set(TL_GALILEOSKY_TERMINAL_ID "" CACHE STRING
    "Optional 15-digit Galileosky terminal ID; empty uses the STM32 factory UID")
set(TL_RS485_TEST_BAUD "9600" CACHE STRING
    "Скорость USART6 только для ARM-образа с TL_ENABLE_RS485_TEST_MODE=ON")

if(NOT TL_RS485_TEST_BAUD MATCHES "^[1-9][0-9]*$")
  message(FATAL_ERROR "TL_RS485_TEST_BAUD must be a positive integer")
endif()
if((TL_ENABLE_RS485_TEST_MODE AND TL_ENABLE_RS485_H2_TEST_MODE) OR
   (TL_ENABLE_GALILEOSKY_TX AND
    (TL_ENABLE_RS485_TEST_MODE OR TL_ENABLE_RS485_H2_TEST_MODE)))
  message(FATAL_ERROR "RS-485 H1, H2 and Galileosky TX test modes are mutually exclusive")
endif()
if(TL_ENABLE_UTC_SETUP_COMMISSIONING AND
   (TL_ENABLE_UTC_RUNTIME_OBSERVE_ONLY OR TL_ENABLE_RTC_BOOTSTRAP_COMMISSIONING))
  message(FATAL_ERROR "UTC setup commissioning is mutually exclusive with RTC observe-only and bootstrap commissioning")
endif()
if(NOT TL_GALILEOSKY_TERMINAL_ID STREQUAL "")
  string(LENGTH "${TL_GALILEOSKY_TERMINAL_ID}" TL_GALILEOSKY_TERMINAL_ID_LENGTH)
  if(NOT TL_GALILEOSKY_TERMINAL_ID MATCHES "^[0-9]+$" OR
     NOT TL_GALILEOSKY_TERMINAL_ID_LENGTH EQUAL 15)
    message(FATAL_ERROR
      "TL_GALILEOSKY_TERMINAL_ID must be empty or exactly 15 decimal digits")
  endif()
endif()

if(TL_ENABLE_NUCLEO_LD2)
  set(TL_ENABLE_NUCLEO_LD2_VALUE 1)
else()
  set(TL_ENABLE_NUCLEO_LD2_VALUE 0)
endif()
if(TL_ENABLE_UTC_RUNTIME_OBSERVE_ONLY)
  set(TL_ENABLE_UTC_RUNTIME_OBSERVE_ONLY_VALUE 1)
else()
  set(TL_ENABLE_UTC_RUNTIME_OBSERVE_ONLY_VALUE 0)
endif()
if(TL_ENABLE_UTC_SETUP_COMMISSIONING)
  set(TL_ENABLE_UTC_SETUP_COMMISSIONING_VALUE 1)
else()
  set(TL_ENABLE_UTC_SETUP_COMMISSIONING_VALUE 0)
endif()
if(TL_ENABLE_RTC_BOOTSTRAP_COMMISSIONING)
  set(TL_ENABLE_RTC_BOOTSTRAP_COMMISSIONING_VALUE 1)
else()
  set(TL_ENABLE_RTC_BOOTSTRAP_COMMISSIONING_VALUE 0)
endif()
if(TL_ENABLE_GALILEOSKY_TX)
  set(TL_ENABLE_GALILEOSKY_TX_VALUE 1)
else()
  set(TL_ENABLE_GALILEOSKY_TX_VALUE 0)
endif()

add_library(tl_model STATIC
  App/src/channel_model.c App/src/app.c App/src/device_identity.c
  App/src/galileosky_telemetry_encoder.c App/src/galileosky_delivery.c App/src/measurement_cycle.c
  App/src/microsecond_time.c App/src/rtc_adapter.c App/src/rtc_commissioning.c App/src/rtc_trust_core.c
  App/src/utc_anchor.c App/src/utc_service.c App/src/utc_time_service.c App/src/utc_runtime.c App/src/utc_setup_session.c
  App/src/utc_arm_trace.c
  App/src/onewire_bus.c App/src/ds18b20.c App/src/poll_indicator.c
  App/src/nextion_protocol.c App/src/nextion_display.c App/src/nextion_diagnostics.c App/src/rs485_transport.c App/src/rs485_dma_rx.c App/src/channel_service.c
  App/src/channel_snapshot.c App/src/telemetry_snapshot.c App/src/telemetry_snapshot_store.c App/src/nextion_snapshot_transfer.c App/src/config_journal.c App/src/flash_stm32.c App/src/flash_diagnostic.c)
target_include_directories(tl_model PUBLIC App/include)
target_compile_options(tl_model PRIVATE -Wall -Wextra -Wpedantic -Werror)
target_compile_definitions(tl_model PRIVATE
  TL_ENABLE_NUCLEO_LD2=${TL_ENABLE_NUCLEO_LD2_VALUE}
  TL_ENABLE_UTC_RUNTIME_OBSERVE_ONLY=${TL_ENABLE_UTC_RUNTIME_OBSERVE_ONLY_VALUE}
  TL_ENABLE_UTC_SETUP_COMMISSIONING=${TL_ENABLE_UTC_SETUP_COMMISSIONING_VALUE}
  TL_ENABLE_RTC_BOOTSTRAP_COMMISSIONING=${TL_ENABLE_RTC_BOOTSTRAP_COMMISSIONING_VALUE}
  TL_ENABLE_GALILEOSKY_TX=${TL_ENABLE_GALILEOSKY_TX_VALUE}
  TL_GALILEOSKY_TERMINAL_ID=\"${TL_GALILEOSKY_TERMINAL_ID}\")
if(TL_ENABLE_FLASH_DIAGNOSTICS)
  target_compile_definitions(tl_model PRIVATE TL_ENABLE_FLASH_DIAGNOSTICS=1)
else()
  target_compile_definitions(tl_model PRIVATE TL_ENABLE_FLASH_DIAGNOSTICS=0)
endif()
if(TL_ENABLE_RS485_TEST_MODE)
  target_compile_definitions(tl_model PRIVATE TL_ENABLE_RS485_TEST_MODE=1)
  set(TL_RS485_UART_BAUD_VALUE ${TL_RS485_TEST_BAUD})
else()
  target_compile_definitions(tl_model PRIVATE TL_ENABLE_RS485_TEST_MODE=0)
  # Production and Flash-diagnostic images must never inherit a bench baud.
  set(TL_RS485_UART_BAUD_VALUE 115200)
endif()
if(TL_ENABLE_RS485_H2_TEST_MODE)
  target_compile_definitions(tl_model PRIVATE TL_ENABLE_RS485_H2_TEST_MODE=1)
else()
  target_compile_definitions(tl_model PRIVATE TL_ENABLE_RS485_H2_TEST_MODE=0)
endif()
target_compile_definitions(tl_model PRIVATE TL_RS485_UART_BAUD=${TL_RS485_UART_BAUD_VALUE})

if(NOT TL_BUILD_FIRMWARE)
  enable_testing()
  add_executable(channel_model_test tests/host/channel_model_test.c)
  target_link_libraries(channel_model_test PRIVATE tl_model)
  add_test(NAME channel_model COMMAND channel_model_test)
  add_executable(telemetry_snapshot_test tests/host/telemetry_snapshot_test.c)
  target_link_libraries(telemetry_snapshot_test PRIVATE tl_model)
  target_compile_options(telemetry_snapshot_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME telemetry_snapshot COMMAND telemetry_snapshot_test)
  add_executable(telemetry_snapshot_store_test tests/host/telemetry_snapshot_store_test.c)
  target_link_libraries(telemetry_snapshot_store_test PRIVATE tl_model)
  target_compile_options(telemetry_snapshot_store_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME telemetry_snapshot_store COMMAND telemetry_snapshot_store_test)
  add_executable(telemetry_snapshot_api_test tests/host/telemetry_snapshot_api_test.c)
  target_link_libraries(telemetry_snapshot_api_test PRIVATE tl_model)
  target_compile_options(telemetry_snapshot_api_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME telemetry_snapshot_api COMMAND telemetry_snapshot_api_test)
  add_executable(device_identity_test tests/host/device_identity_test.c)
  target_link_libraries(device_identity_test PRIVATE tl_model)
  target_compile_options(device_identity_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME device_identity COMMAND device_identity_test)
  add_executable(galileosky_telemetry_encoder_test
    tests/host/galileosky_telemetry_encoder_test.c)
  target_link_libraries(galileosky_telemetry_encoder_test PRIVATE tl_model)
  target_compile_options(galileosky_telemetry_encoder_test PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME galileosky_telemetry_encoder
    COMMAND galileosky_telemetry_encoder_test)
  add_executable(galileosky_delivery_test tests/host/galileosky_delivery_test.c)
  target_link_libraries(galileosky_delivery_test PRIVATE tl_model)
  target_compile_options(galileosky_delivery_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME galileosky_delivery COMMAND galileosky_delivery_test)
  add_executable(galileosky_link_status_test tests/host/galileosky_link_status_test.c)
  target_link_libraries(galileosky_link_status_test PRIVATE tl_model)
  target_compile_options(galileosky_link_status_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME galileosky_link_status COMMAND galileosky_link_status_test)
  add_executable(rtc_trust_core_test tests/host/rtc_trust_core_test.c)
  target_link_libraries(rtc_trust_core_test PRIVATE tl_model)
  target_compile_options(rtc_trust_core_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME rtc_trust_core COMMAND rtc_trust_core_test)
  add_executable(utc_anchor_test tests/host/utc_anchor_test.c)
  target_link_libraries(utc_anchor_test PRIVATE tl_model)
  target_compile_options(utc_anchor_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME utc_anchor COMMAND utc_anchor_test)
  add_executable(measurement_cycle_test tests/host/measurement_cycle_test.c)
  target_link_libraries(measurement_cycle_test PRIVATE tl_model)
  target_compile_options(measurement_cycle_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME measurement_cycle COMMAND measurement_cycle_test)
  add_executable(rtc_adapter_test
    tests/host/rtc_adapter_test.c tests/host/rtc_fake.c)
  target_link_libraries(rtc_adapter_test PRIVATE tl_model)
  target_include_directories(rtc_adapter_test PRIVATE tests/host)
  target_compile_options(rtc_adapter_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME rtc_adapter COMMAND rtc_adapter_test)
  add_executable(rtc_commissioning_test
    tests/host/rtc_commissioning_test.c tests/host/rtc_fake.c)
  target_link_libraries(rtc_commissioning_test PRIVATE tl_model)
  target_include_directories(rtc_commissioning_test PRIVATE tests/host)
  target_compile_options(rtc_commissioning_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME rtc_commissioning COMMAND rtc_commissioning_test)
  add_executable(utc_time_service_test
    tests/host/utc_time_service_test.c tests/host/rtc_fake.c)
  target_link_libraries(utc_time_service_test PRIVATE tl_model)
  target_include_directories(utc_time_service_test PRIVATE tests/host)
  target_compile_options(utc_time_service_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME utc_time_service COMMAND utc_time_service_test)
  add_executable(utc_runtime_test tests/host/utc_runtime_test.c tests/host/rtc_fake.c)
  target_link_libraries(utc_runtime_test PRIVATE tl_model)
  target_include_directories(utc_runtime_test PRIVATE tests/host)
  target_compile_options(utc_runtime_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME utc_runtime COMMAND utc_runtime_test)
  add_executable(utc_setup_session_test tests/host/utc_setup_session_test.c tests/host/rtc_fake.c)
  target_link_libraries(utc_setup_session_test PRIVATE tl_model)
  target_include_directories(utc_setup_session_test PRIVATE tests/host)
  target_compile_options(utc_setup_session_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME utc_setup_session COMMAND utc_setup_session_test)
  add_executable(utc_nextion_integration_test
    tests/host/utc_nextion_integration_test.c tests/host/rtc_fake.c)
  target_link_libraries(utc_nextion_integration_test PRIVATE tl_model)
  target_include_directories(utc_nextion_integration_test PRIVATE tests/host)
  target_compile_options(utc_nextion_integration_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME utc_nextion_integration COMMAND utc_nextion_integration_test)
  add_executable(utc_arm_trace_test tests/host/utc_arm_trace_test.c App/src/utc_arm_trace.c)
  target_include_directories(utc_arm_trace_test PRIVATE App/include)
  target_compile_definitions(utc_arm_trace_test PRIVATE TL_ENABLE_UTC_SETUP_COMMISSIONING=1)
  target_compile_options(utc_arm_trace_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME utc_arm_trace COMMAND utc_arm_trace_test)
  add_executable(ds18b20_test tests/host/ds18b20_test.c tests/host/onewire_fake.c)
  target_link_libraries(ds18b20_test PRIVATE tl_model)
  target_include_directories(ds18b20_test PRIVATE tests/host)
  target_compile_options(ds18b20_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME ds18b20 COMMAND ds18b20_test)
  add_executable(poll_indicator_test
    tests/host/poll_indicator_test.c tests/host/onewire_fake.c)
  target_link_libraries(poll_indicator_test PRIVATE tl_model)
  target_include_directories(poll_indicator_test PRIVATE tests/host)
  target_compile_options(poll_indicator_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME poll_indicator COMMAND poll_indicator_test)
  add_executable(nextion_protocol_test tests/host/nextion_protocol_test.c)
  target_link_libraries(nextion_protocol_test PRIVATE tl_model)
  target_compile_options(nextion_protocol_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME nextion_protocol COMMAND nextion_protocol_test)
  add_executable(nextion_display_test tests/host/nextion_display_test.c)
  target_link_libraries(nextion_display_test PRIVATE tl_model)
  target_compile_options(nextion_display_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME nextion_display COMMAND nextion_display_test)
  add_executable(nextion_snapshot_transfer_test tests/host/nextion_snapshot_transfer_test.c)
  target_link_libraries(nextion_snapshot_transfer_test PRIVATE tl_model)
  target_compile_options(nextion_snapshot_transfer_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME nextion_snapshot_transfer COMMAND nextion_snapshot_transfer_test)
  add_executable(config_journal_test tests/host/config_journal_test.c)
  target_link_libraries(config_journal_test PRIVATE tl_model)
  target_compile_options(config_journal_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  if(TL_ENABLE_FLASH_DIAGNOSTICS)
    target_compile_definitions(config_journal_test PRIVATE TL_ENABLE_FLASH_DIAGNOSTICS=1)
  endif()
  add_test(NAME config_journal COMMAND config_journal_test)
  add_executable(flash_stm32_test tests/host/flash_stm32_test.c)
  target_link_libraries(flash_stm32_test PRIVATE tl_model)
  target_compile_options(flash_stm32_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  if(TL_ENABLE_FLASH_DIAGNOSTICS)
    target_compile_definitions(flash_stm32_test PRIVATE TL_ENABLE_FLASH_DIAGNOSTICS=1)
  endif()
  add_test(NAME flash_stm32 COMMAND flash_stm32_test)
  add_executable(flash_diagnostic_test tests/host/flash_diagnostic_test.c)
  target_link_libraries(flash_diagnostic_test PRIVATE tl_model)
  target_compile_options(flash_diagnostic_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  if(TL_ENABLE_FLASH_DIAGNOSTICS)
    target_compile_definitions(flash_diagnostic_test PRIVATE TL_ENABLE_FLASH_DIAGNOSTICS=1)
  endif()
  add_test(NAME flash_diagnostic COMMAND flash_diagnostic_test)
  add_executable(nextion_diagnostics_test tests/host/nextion_diagnostics_test.c)
  target_link_libraries(nextion_diagnostics_test PRIVATE tl_model)
  target_compile_options(nextion_diagnostics_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME nextion_diagnostics COMMAND nextion_diagnostics_test)
  add_executable(nextion_stm32_recovery_test
    tests/host/nextion_stm32_recovery_test.c
    tests/host/hal_mock/hal_uart_mock.c
    App/src/nextion_stm32.c)
  target_link_libraries(nextion_stm32_recovery_test PRIVATE tl_model)
  target_include_directories(nextion_stm32_recovery_test BEFORE PRIVATE tests/host/hal_mock)
  target_compile_options(nextion_stm32_recovery_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME nextion_stm32_recovery COMMAND nextion_stm32_recovery_test)
  add_executable(nextion_utc_calendar_presentation_test
    tests/host/nextion_utc_calendar_presentation_test.c
    tests/host/hal_mock/hal_uart_mock.c
    App/src/nextion_stm32.c)
  target_link_libraries(nextion_utc_calendar_presentation_test PRIVATE tl_model)
  target_include_directories(nextion_utc_calendar_presentation_test BEFORE PRIVATE tests/host/hal_mock)
  target_compile_definitions(nextion_utc_calendar_presentation_test PRIVATE
    TL_ENABLE_UTC_SETUP_COMMISSIONING=1)
  target_compile_options(nextion_utc_calendar_presentation_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME nextion_utc_calendar_presentation COMMAND nextion_utc_calendar_presentation_test)
  add_executable(rs485_transport_test tests/host/rs485_transport_test.c)
  target_link_libraries(rs485_transport_test PRIVATE tl_model)
  target_compile_options(rs485_transport_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME rs485_transport COMMAND rs485_transport_test)
  add_executable(rs485_h2_test tests/host/rs485_h2_test.c App/src/rs485_h2_test.c)
  target_link_libraries(rs485_h2_test PRIVATE tl_model)
  target_compile_options(rs485_h2_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME rs485_h2 COMMAND rs485_h2_test)
  add_executable(rs485_dma_rx_test tests/host/rs485_dma_rx_test.c App/src/rs485_h2_test.c)
  target_link_libraries(rs485_dma_rx_test PRIVATE tl_model)
  target_compile_options(rs485_dma_rx_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME rs485_dma_rx COMMAND rs485_dma_rx_test)
  # MinSizeRel defines NDEBUG globally.  Keep assertions active in test
  # executables only: tl_model still compiles with the production -Os/NDEBUG
  # flags, while test assertions remain real checks under -Werror.
  if(CMAKE_BUILD_TYPE STREQUAL "MinSizeRel")
    get_property(TL_HOST_BUILD_TARGETS DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(TL_HOST_BUILD_TARGET IN LISTS TL_HOST_BUILD_TARGETS)
      if(NOT TL_HOST_BUILD_TARGET STREQUAL "tl_model")
        target_compile_options(${TL_HOST_BUILD_TARGET} PRIVATE -UNDEBUG)
      endif()
    endforeach()
  endif()
  return()
endif()

if(TL_ENABLE_RS485_H2_TEST_MODE)
  # This protocol object is omitted from ordinary and flash-diagnostic ARM
  # images; host tests compile it directly above.
  target_sources(tl_model PRIVATE App/src/rs485_h2_test.c)
endif()

target_compile_definitions(tl_model PRIVATE TL_TARGET_STM32 STM32F446xx USE_HAL_DRIVER)
target_include_directories(tl_model PRIVATE Inc Drivers/STM32F4xx_HAL_Driver/Inc
  Drivers/CMSIS/Include Drivers/CMSIS/Device/ST/STM32F4xx/Include)
target_compile_options(tl_model PRIVATE
  -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard -ffunction-sections -fdata-sections)

set(TL_HAL_SOURCES
  Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal.c
  Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_cortex.c
  Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_dma.c
  Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_dma_ex.c
  Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_flash.c
  Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_flash_ex.c
  Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_gpio.c
  Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_pwr.c
  Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_pwr_ex.c
  Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_rcc.c
  Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_rcc_ex.c
  Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_rtc.c
  Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_rtc_ex.c
  Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_tim.c
  Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_tim_ex.c
  Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_uart.c)

add_executable(temperature_logger.elf
  Src/main.c Src/gpio.c Src/tim.c Src/usart.c Src/stm32f4xx_hal_msp.c Src/stm32f4xx_it.c
  Src/system_stm32f4xx.c Src/startup_stm32f446xx.s App/src/onewire_stm32.c App/src/nextion_stm32.c App/src/rs485_stm32.c App/src/rtc_stm32.c ${TL_HAL_SOURCES})
target_link_libraries(temperature_logger.elf PRIVATE tl_model)
target_include_directories(temperature_logger.elf PRIVATE
  Inc App/include Drivers/STM32F4xx_HAL_Driver/Inc
  Drivers/CMSIS/Include Drivers/CMSIS/Device/ST/STM32F4xx/Include)
target_compile_definitions(temperature_logger.elf PRIVATE STM32F446xx USE_HAL_DRIVER TL_TARGET_STM32
  TL_RS485_UART_BAUD=${TL_RS485_UART_BAUD_VALUE}
  TL_ENABLE_RTC_BOOTSTRAP_COMMISSIONING=${TL_ENABLE_RTC_BOOTSTRAP_COMMISSIONING_VALUE}
  TL_ENABLE_UTC_SETUP_COMMISSIONING=${TL_ENABLE_UTC_SETUP_COMMISSIONING_VALUE})
target_compile_options(temperature_logger.elf PRIVATE
  -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard -ffunction-sections -fdata-sections
  -Wall -Wextra -Wpedantic)
target_link_options(temperature_logger.elf PRIVATE
  -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard
  -T${CMAKE_SOURCE_DIR}/STM32F446RETX_FLASH.ld -Wl,--gc-sections
  -Wl,-Map=${CMAKE_BINARY_DIR}/temperature_logger.map
  --specs=nano.specs --specs=nosys.specs)
if(TL_TIME_MODEL_LINK_SMOKE)
  target_sources(temperature_logger.elf PRIVATE
    tests/arm/time_model_link_smoke.c)
  target_link_options(temperature_logger.elf PRIVATE
    -Wl,--undefined=tl_time_model_link_smoke)
endif()
if(TL_RTC_BOOTSTRAP_LINK_SMOKE)
  target_sources(temperature_logger.elf PRIVATE
    tests/arm/rtc_bootstrap_link_smoke.c)
  target_link_options(temperature_logger.elf PRIVATE
    -Wl,--undefined=tl_rtc_bootstrap_link_smoke)
endif()
add_custom_command(TARGET temperature_logger.elf POST_BUILD
  COMMAND ${CMAKE_OBJCOPY} -O ihex $<TARGET_FILE:temperature_logger.elf> ${CMAKE_BINARY_DIR}/temperature_logger.hex
  COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:temperature_logger.elf> ${CMAKE_BINARY_DIR}/temperature_logger.bin
  COMMAND ${CMAKE_SIZE} $<TARGET_FILE:temperature_logger.elf>
    COMMAND ${CMAKE_COMMAND}
      -DMAP_FILE=${CMAKE_BINARY_DIR}/temperature_logger.map
      -DBIN_FILE=${CMAKE_BINARY_DIR}/temperature_logger.bin
      -DELF_FILE=$<TARGET_FILE:temperature_logger.elf>
      -DREADELF_EXECUTABLE=${CMAKE_READELF}
      -P ${CMAKE_SOURCE_DIR}/cmake/check_flash_map.cmake
  VERBATIM)
