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

# External 6502-style bus on GP2-GP15 ($C200-$CFFF and $D100-$DFFF), see EXT_BUS.md.
# cmake -DEXT_BUS=OFF gives the original emulator (those ranges are RAM again).
option(EXT_BUS "Map \$C200-\$CFFF and \$D100-\$DFFF to the external bus (PIO)" ON)

add_executable(apple1 main.c aci.c hw_config.c ext_bus.c)
target_compile_definitions(apple1 PRIVATE APPLE1_ROOT="${APPLE1_ROOT}")
# System clock in kHz. 200000 = overclock (needs ~1.15 V core, set automatically); 0 = SDK default.
set(SYS_CLOCK_KHZ 200000 CACHE STRING "System clock in kHz, 0 = SDK default (see EXT_BUS.md)")
target_compile_definitions(apple1 PRIVATE SYS_CLOCK_KHZ=${SYS_CLOCK_KHZ})
option(EXT_IRQ "Interrupt inputs: IRQ on GP22, NMI on GP21 (needs EXT_BUS)" ON)
option(EXT_WIN_8000 "Also map \$8000-\$BFFF to the external bus (needs EXT_BUS)" ON)
option(AUTO_ROM_OVERWRITE "Boot-time AUTO images may replace ROM pages, e.g. the Woz Monitor at \$FF00" ON)
if (AUTO_ROM_OVERWRITE)
    target_compile_definitions(apple1 PRIVATE AUTO_ROM_OVERWRITE=1)
else()
    target_compile_definitions(apple1 PRIVATE AUTO_ROM_OVERWRITE=0)
endif()
if (EXT_BUS)
    target_compile_definitions(apple1 PRIVATE EXT_BUS_ENABLE=1)
    if (EXT_IRQ)
        target_compile_definitions(apple1 PRIVATE EXT_IRQ=1)
    else()
        target_compile_definitions(apple1 PRIVATE EXT_IRQ=0)
    endif()
    if (EXT_WIN_8000)
        target_compile_definitions(apple1 PRIVATE EXT_WIN_8000=1)
    else()
        target_compile_definitions(apple1 PRIVATE EXT_WIN_8000=0)
    endif()
    pico_generate_pio_header(apple1 ${CMAKE_CURRENT_LIST_DIR}/ext_bus.pio)
else()
    target_compile_definitions(apple1 PRIVATE EXT_BUS_ENABLE=0)
endif()
target_include_directories(apple1 PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(apple1 PRIVATE -O2 -Wall)
#target_link_libraries(apple1 pico_stdlib no-OS-FatFS-SD-SDIO-SPI-RPi-Pico)
target_link_libraries(apple1 pico_stdlib hardware_adc hardware_pio hardware_clocks hardware_vreg no-OS-FatFS-SD-SDIO-SPI-RPi-Pico)

# Console over USB CDC, not UART
pico_enable_stdio_usb(apple1 1)
pico_enable_stdio_uart(apple1 0)

pico_add_extra_outputs(apple1)
