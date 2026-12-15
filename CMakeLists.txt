# esp32sgi: Silicon Graphics' IRIS Indigo R3000 (IP12) on the M5Stack Tab5 only (target
# esp32p4: idf.py -B build-tab5 -DIDF_TARGET=esp32p4
# -DSDKCONFIG=build-tab5/sdkconfig ...). The user's order: the MIPS
# emulator on the Tab5 first, sdlsgi (SDL 3, ../sdlsgi) after.
cmake_minimum_required(VERSION 3.16)

# The shared board runtime: ../esp32emu
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../esp32emu/components")

# The Tab5: the board's settings from ../esp32emu after this project's
if(IDF_TARGET STREQUAL "esp32p4" OR "$ENV{IDF_TARGET}" STREQUAL "esp32p4")
    set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults"
                           "${CMAKE_CURRENT_LIST_DIR}/../esp32emu/boards/m5stack_tab5/sdkconfig.defaults")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
if(NOT IDF_TARGET STREQUAL "esp32p4")
    message(FATAL_ERROR "esp32sgi runs on the M5Stack Tab5 only: "
        "idf.py -B build-tab5 -DIDF_TARGET=esp32p4 -DSDKCONFIG=build-tab5/sdkconfig build.")
endif()
idf_build_set_property(MINIMAL_BUILD ON)
# A measurement build (not committed): the DSP's paths counted (esp32emu's dsp56k.h DSP56K_PATHSTAT)
if(DEFINED ENV{SGI_DSPPATH})
    idf_build_set_property(COMPILE_DEFINITIONS "DSP56K_PATHSTAT" APPEND)
endif()
# its own components (the BSP, esp_hosted, ...): its own lock file
idf_build_set_property(DEPENDENCIES_LOCK "${CMAKE_CURRENT_LIST_DIR}/dependencies.lock.esp32p4")
project(esp32sgi)

# The boot PROM (SGI's, not in git: roms/README.md) goes to its partition on
# "idf.py flash"
if(EXISTS "${CMAKE_SOURCE_DIR}/roms/ip12prom.bin")
    esptool_py_flash_to_partition(flash "prom_ip12" "${CMAKE_SOURCE_DIR}/roms/ip12prom.bin")
endif()
