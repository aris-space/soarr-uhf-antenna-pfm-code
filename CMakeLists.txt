cmake_minimum_required(VERSION 3.25...3.30)


# -----------------------------------------------------------------------------
# Optional prebuilt Pico SDK helper tools
# -----------------------------------------------------------------------------

# use pre-built picotool if present:
if(EXISTS "$ENV{PICO_DEV_PATH}/picotool/2.2.0-a4/picotool")
  set(picotool_DIR $ENV{PICO_DEV_PATH}/picotool/2.2.0-a4/picotool)
  message(STATUS "picotool found in: " ${picotool_DIR})
else()
  message(STATUS "picotool not found, need to build it.")
endif()

# use pre-built pioasm if present:
# if(EXISTS "$ENV{PICO_SDK_PATH}/../pioasm")
#   set(pioasm_DIR $ENV{PICO_SDK_PATH}/../pioasm)
#   message(STATUS "pioasm found in: " ${pioasm_DIR})
#   add_executable(Pioasm IMPORTED)
#   set_property(TARGET Pioasm PROPERTY IMPORTED_LOCATION  ${pioasm_DIR})
#   set(Pioasm_FOUND 1)
# else()
#   message(STATUS "pioasm not found, need to build it.")
# endif()

# -----------------------------------------------------------------------------
# Target board/platform selection
# -----------------------------------------------------------------------------
# settings for the board and hardware used
set(PICO_PLATFORM rp2350)
set(PICO_BOARD pico2 CACHE STRING "Board type")

# -----------------------------------------------------------------------------
# Pico SDK import (must happen before project())
# -----------------------------------------------------------------------------
# initialize the SDK based on PICO_SDK_PATH
# note: this must happen before project()
# Include build functions from Pico SDK
include($ENV{PICO_SDK_PATH}/external/pico_sdk_import.cmake)

# -----------------------------------------------------------------------------
# Project definition and language standards
# -----------------------------------------------------------------------------
# set the project name, languages and version
project(uhf_antenna_test C CXX ASM)

# set C and C++ standard to be used
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)


# Initialize Pico SDK after project() is declared.
# Initialise the Raspberry Pi Pico SDK
pico_sdk_init()

message(STATUS "Pico SDK version is: " ${PICO_SDK_VERSION_STRING})

# -----------------------------------------------------------------------------
# FreeRTOS kernel import and configuration interface target
# -----------------------------------------------------------------------------
# Interface target carrying FreeRTOS compile options/include paths.
add_library(freertos_config INTERFACE)
# The include path should be set to the directory where you have FreeRTOSConfig.h
target_include_directories(freertos_config SYSTEM INTERFACE include)
target_compile_definitions(freertos_config INTERFACE projCOVERAGE_TEST=0)

# Tell FreeRTOS import script where the kernel sources are.
set(FREERTOS_KERNEL_PATH ${CMAKE_SOURCE_DIR}/FreeRTOS)
include(FreeRTOS_Kernel_Import.cmake)

# -----------------------------------------------------------------------------
# Application target
# -----------------------------------------------------------------------------
# Collect all application C sources automatically.
file(GLOB APP_SOURCES CONFIGURE_DEPENDS
  ${CMAKE_SOURCE_DIR}/src/*.c)
file(GLOB RTT_SOURCES CONFIGURE_DEPENDS
  ${CMAKE_SOURCE_DIR}/SEGGER_RTT/*.c)
file(GLOB RTT_ASM_SOURCES CONFIGURE_DEPENDS
  ${CMAKE_SOURCE_DIR}/SEGGER_RTT/*.S)
file(GLOB SYSTEMVIEW_SOURCES CONFIGURE_DEPENDS
  ${CMAKE_SOURCE_DIR}/SEGGER_SystemView/*.c)
  file(GLOB LIB_SOURCES CONFIGURE_DEPENDS
  ${CMAKE_SOURCE_DIR}/lib/*.c)

add_executable(${CMAKE_PROJECT_NAME}
  ${APP_SOURCES}
  ${RTT_SOURCES}
  ${RTT_ASM_SOURCES}
  ${SYSTEMVIEW_SOURCES}
  ${LIB_SOURCES})


# Binary metadata used by Pico tools.
pico_set_program_name(${CMAKE_PROJECT_NAME} "${PROJECT_NAME}")
pico_set_program_version(${CMAKE_PROJECT_NAME} "0.1")

# Enable USB stdio, disable UART stdio.
pico_enable_stdio_uart(${CMAKE_PROJECT_NAME} 0)
pico_enable_stdio_usb(${CMAKE_PROJECT_NAME} 1)

# Project include paths for application sources/config headers.
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    ${CMAKE_SOURCE_DIR}/lib
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/SEGGER_RTT
    ${CMAKE_SOURCE_DIR}/SEGGER_SystemView)

# Core Pico + FreeRTOS dependencies.
target_link_libraries(${CMAKE_PROJECT_NAME}
    pico_stdlib
    hardware_timer
    hardware_i2c
    pico_unique_id
    pico_multicore
    FreeRTOS-Kernel
    FreeRTOS-Kernel-Heap4)

# Print linker memory-region usage (FLASH/RAM) and cross-reference table at link time.
target_link_options(${CMAKE_PROJECT_NAME} PRIVATE
  -Wl,--cref,--print-memory-usage)

# to avoid that it shows up as 'Reset' USB device, see https://forums.raspberrypi.com/viewtopic.php?t=324909
add_compile_options(-DPICO_STDIO_USB_ENABLE_RESET_VIA_VENDOR_INTERFACE=0)

add_custom_command(TARGET ${CMAKE_PROJECT_NAME} POST_BUILD
  COMMAND arm-none-eabi-size "${CMAKE_PROJECT_NAME}.elf"
  COMMENT "Printing code and data size"
)


# Generate UF2/bin/map/disassembly and other standard Pico artifacts.
pico_add_extra_outputs(${CMAKE_PROJECT_NAME})


