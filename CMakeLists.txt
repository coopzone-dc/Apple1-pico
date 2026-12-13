cmake_minimum_required(VERSION 3.13)

# Pico SDK (set PICO_SDK_PATH in your environment or with -DPICO_SDK_PATH=...)
if (NOT PICO_SDK_PATH AND DEFINED ENV{PICO_SDK_PATH})
    set(PICO_SDK_PATH $ENV{PICO_SDK_PATH})
endif()
include(${PICO_SDK_PATH}/external/pico_sdk_import.cmake)

project(apple1_pico C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

# SD card support: carlk3's no-OS-FatFS-SD-SDIO-SPI-RPi-Pico (FatFs over SPI/SDIO).
# Supports RP2040 (Pico) and RP2350 (Pico 2).
#   git submodule add https://github.com/carlk3/no-OS-FatFS-SD-SDIO-SPI-RPi-Pico lib/no-OS-FatFS-SD-SDIO-SPI-RPi-Pico
# (or point FATFS_DIR at a copy you already have)
set(FATFS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/lib/no-OS-FatFS-SD-SDIO-SPI-RPi-Pico" CACHE PATH
    "no-OS-FatFS-SD-SDIO-SPI-RPi-Pico checkout")
if (NOT EXISTS "${FATFS_DIR}/src/CMakeLists.txt")
    message(FATAL_ERROR "FatFs SD library not found in ${FATFS_DIR} - see comment above")
endif()
add_subdirectory(${FATFS_DIR}/src build_fatfs)

# Folder on the SD card that holds everything the emulator uses (roms/ and tape/ live inside it).
# Choose it at configure time:  cmake -DAPPLE1_ROOT=myfolder ..   (no slashes; default "apple1")
set(APPLE1_ROOT "apple1" CACHE STRING "Root folder on the SD card, no slashes")
if (NOT APPLE1_ROOT MATCHES "^[A-Za-z0-9_][A-Za-z0-9_.-]*$")
    message(FATAL_ERROR "APPLE1_ROOT must be a plain folder name (no slashes), got: '${APPLE1_ROOT}'")
endif()

# The emulated 68B50 ACIA and its second USB CDC interface are optional;
# enable them with -DAPPLE1_ENABLE_ACIA=ON.
option(APPLE1_ENABLE_ACIA "Build the 68B50 ACIA and second USB CDC interface" OFF)
if (APPLE1_ENABLE_ACIA)
    set(APPLE1_ENABLE_ACIA_VALUE 1)
else()
    set(APPLE1_ENABLE_ACIA_VALUE 0)
endif()

# The four-LED output latch at $C500 is optional and disabled by default.
option(APPLE1_ENABLE_LED_LATCH "Build the four-LED output latch at $C500" OFF)
if (APPLE1_ENABLE_LED_LATCH)
    set(APPLE1_ENABLE_LED_LATCH_VALUE 1)
else()
    set(APPLE1_ENABLE_LED_LATCH_VALUE 0)
endif()

add_executable(apple1 main.c aci.c hw_config.c usb_descriptors.c)
target_compile_definitions(apple1 PRIVATE
    APPLE1_ROOT="${APPLE1_ROOT}"
    APPLE1_ENABLE_ACIA=${APPLE1_ENABLE_ACIA_VALUE}
    APPLE1_ENABLE_LED_LATCH=${APPLE1_ENABLE_LED_LATCH_VALUE})
target_include_directories(apple1 PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(apple1 PRIVATE -O2 -Wall)
target_compile_definitions(apple1 PRIVATE CFG_TUSB_OS=OPT_OS_PICO
    PICO_STDIO_USB_ENABLE_IRQ_BACKGROUND_TASK=0
    PICO_STDIO_USB_ENABLE_TINYUSB_INIT=0)
#target_link_libraries(apple1 pico_stdlib no-OS-FatFS-SD-SDIO-SPI-RPi-Pico)
target_link_libraries(apple1 pico_stdlib pico_unique_id tinyusb_device hardware_adc no-OS-FatFS-SD-SDIO-SPI-RPi-Pico)

# Console over USB CDC, not UART
pico_enable_stdio_usb(apple1 1)
pico_enable_stdio_uart(apple1 0)

pico_add_extra_outputs(apple1)
