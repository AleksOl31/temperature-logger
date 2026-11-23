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
set(TL_RS485_TEST_BAUD "9600" CACHE STRING
    "Скорость USART6 только для ARM-образа с TL_ENABLE_RS485_TEST_MODE=ON")

if(NOT TL_RS485_TEST_BAUD MATCHES "^[1-9][0-9]*$")
  message(FATAL_ERROR "TL_RS485_TEST_BAUD must be a positive integer")
endif()
if(TL_ENABLE_RS485_TEST_MODE AND TL_ENABLE_RS485_H2_TEST_MODE)
  message(FATAL_ERROR "H1 and H2 RS-485 test modes are mutually exclusive")
endif()

if(TL_ENABLE_NUCLEO_LD2)
  set(TL_ENABLE_NUCLEO_LD2_VALUE 1)
else()
  set(TL_ENABLE_NUCLEO_LD2_VALUE 0)
endif()

add_library(tl_model STATIC
  App/src/channel_model.c App/src/app.c App/src/microsecond_time.c
  App/src/onewire_bus.c App/src/ds18b20.c App/src/poll_indicator.c
  App/src/nextion_protocol.c App/src/nextion_display.c App/src/nextion_diagnostics.c App/src/rs485_transport.c App/src/rs485_dma_rx.c App/src/channel_service.c
  App/src/channel_snapshot.c App/src/telemetry_snapshot.c App/src/telemetry_snapshot_store.c App/src/nextion_snapshot_transfer.c App/src/config_journal.c App/src/flash_stm32.c App/src/flash_diagnostic.c)
target_include_directories(tl_model PUBLIC App/include)
target_compile_options(tl_model PRIVATE -Wall -Wextra -Wpedantic -Werror)
target_compile_definitions(tl_model PRIVATE TL_ENABLE_NUCLEO_LD2=${TL_ENABLE_NUCLEO_LD2_VALUE})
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
  Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_tim.c
  Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_tim_ex.c
  Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_uart.c)

add_executable(temperature_logger.elf
  Src/main.c Src/gpio.c Src/tim.c Src/usart.c Src/stm32f4xx_hal_msp.c Src/stm32f4xx_it.c
  Src/system_stm32f4xx.c Src/startup_stm32f446xx.s App/src/onewire_stm32.c App/src/nextion_stm32.c App/src/rs485_stm32.c ${TL_HAL_SOURCES})
target_link_libraries(temperature_logger.elf PRIVATE tl_model)
target_include_directories(temperature_logger.elf PRIVATE
  Inc App/include Drivers/STM32F4xx_HAL_Driver/Inc
  Drivers/CMSIS/Include Drivers/CMSIS/Device/ST/STM32F4xx/Include)
target_compile_definitions(temperature_logger.elf PRIVATE STM32F446xx USE_HAL_DRIVER TL_TARGET_STM32
  TL_RS485_UART_BAUD=${TL_RS485_UART_BAUD_VALUE})
target_compile_options(temperature_logger.elf PRIVATE
  -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard -ffunction-sections -fdata-sections
  -Wall -Wextra -Wpedantic)
target_link_options(temperature_logger.elf PRIVATE
  -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard
  -T${CMAKE_SOURCE_DIR}/STM32F446RETX_FLASH.ld -Wl,--gc-sections
  -Wl,-Map=${CMAKE_BINARY_DIR}/temperature_logger.map
  --specs=nano.specs --specs=nosys.specs)
add_custom_command(TARGET temperature_logger.elf POST_BUILD
  COMMAND ${CMAKE_OBJCOPY} -O ihex $<TARGET_FILE:temperature_logger.elf> ${CMAKE_BINARY_DIR}/temperature_logger.hex
  COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:temperature_logger.elf> ${CMAKE_BINARY_DIR}/temperature_logger.bin
  COMMAND ${CMAKE_SIZE} $<TARGET_FILE:temperature_logger.elf>
  COMMAND ${CMAKE_COMMAND} -DMAP_FILE=${CMAKE_BINARY_DIR}/temperature_logger.map -P ${CMAKE_SOURCE_DIR}/cmake/check_flash_map.cmake
  VERBATIM)
