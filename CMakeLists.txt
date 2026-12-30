#
# This file is part of the Pico FIDO2 distribution (https://github.com/polhenarejos/pico-fido2).
# Copyright (c) 2025 Pol Henarejos.
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, version 3.
#
# This program is distributed in the hope that it will be useful, but
# WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
# General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program. If not, see <http://www.gnu.org/licenses/>.
#

cmake_minimum_required(VERSION 3.13)

if(ESP_PLATFORM)
    set(DEBUG_APDU 1)
    set(EXTRA_COMPONENT_DIRS
        src/fido2
        pico-keys-sdk/src
        pico-keys-sdk/config/esp32/components
    )
    include($ENV{IDF_PATH}/tools/cmake/project.cmake)
else()

    if(NOT ENABLE_EMULATION)
        set(PICO_USE_FASTEST_SUPPORTED_CLOCK 1)
        include(pico_sdk_import.cmake)
    endif()

    project(pico_fido2 C CXX ASM)

    set(CMAKE_C_STANDARD 11)
    set(CMAKE_CXX_STANDARD 17)

    add_executable(pico_fido2)
endif()

option(SHIELD_UI "Enable the RP2350-GEEK LCD/UI integration" ON)
option(SHIELD_FORCE_CONFIRM "Always require physical presence, ignoring up_btn=0" ON)
option(SHIELD_FORCE_CCID_CONFIRM "Require physical presence for OpenPGP/PIV private-key operations" ON)
option(SHIELD_ALLOW_SDK_UPDATE "Allow the upstream CMake script to update vendored mbedTLS" OFF)
set(SHIELD_CANCEL_HOLD_MS 1200 CACHE STRING "Hold time on BOOTSEL (ms) that cancels a pending request")
if(SHIELD_CANCEL_HOLD_MS LESS 1)
    message(FATAL_ERROR "SHIELD_CANCEL_HOLD_MS must be at least 1 ms")
endif()

set(SHIELD_BRAND_CONFIG "${CMAKE_CURRENT_LIST_DIR}/../config/default.json" CACHE FILEPATH
    "Brand/identity JSON file; see config/README.md")
set(SHIELD_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/shield_generated")

find_package(Python3 COMPONENTS Interpreter)
if(NOT Python3_Interpreter_FOUND)
    message(FATAL_ERROR "Python 3 is required to generate the brand layer and UI assets")
endif()
set(SHIELD_GEN_ARGS
    --config "${SHIELD_BRAND_CONFIG}"
    --out-dir "${SHIELD_GENERATED_DIR}"
)
if(NOT SHIELD_UI)
    list(APPEND SHIELD_GEN_ARGS --cmake-only)
endif()
execute_process(
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/tools/gen_ui_assets.py" ${SHIELD_GEN_ARGS}
    WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}"
    RESULT_VARIABLE SHIELD_GEN_RESULT
)
if(NOT SHIELD_GEN_RESULT EQUAL 0)
    message(FATAL_ERROR "Brand/UI asset generation failed (config: ${SHIELD_BRAND_CONFIG})")
endif()
include("${SHIELD_GENERATED_DIR}/brand.cmake")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${SHIELD_BRAND_INPUTS})

if(NOT DEFINED USB_VID)
    set(USB_VID 0x1D50 CACHE STRING "USB vendor ID")
endif()
if(NOT DEFINED USB_PID)
    set(USB_PID 0x619B CACHE STRING "USB product ID")
endif()
if(NOT DEFINED USB_PRODUCT_NAME)
    set(USB_PRODUCT_NAME "USB Security Token" CACHE STRING "USB product name (UTF-8 supported)")
endif()
if(NOT DEFINED USB_MANUFACTURER_NAME)
    set(USB_MANUFACTURER_NAME "DIY" CACHE STRING "USB manufacturer name (UTF-8 supported)")
endif()
add_definitions(-DUSB_MANUFACTURER_NAME="${USB_MANUFACTURER_NAME}")
message(STATUS "Brand config:\t\t ${SHIELD_BRAND_CONFIG}")
message(STATUS "USB product name:\t ${USB_PRODUCT_NAME}")
message(STATUS "USB manufacturer name:\t ${USB_MANUFACTURER_NAME}")

if(SHIELD_UI)
    add_definitions(-DSHIELD_UI=1 -DSHIELD_UI_USE_LOCK=1)
    message(STATUS "Shield LCD UI:\t\t enabled")
else()
    add_definitions(-DSHIELD_UI=0)
    message(STATUS "Shield LCD UI:\t\t disabled")
endif()
add_definitions(-DSHIELD_CANCEL_HOLD_MS=${SHIELD_CANCEL_HOLD_MS})
if(SHIELD_FORCE_CONFIRM)
    add_definitions(-DSHIELD_FORCE_CONFIRM=1)
endif()
if(SHIELD_FORCE_CCID_CONFIRM)
    add_definitions(-DSHIELD_FORCE_CCID_CONFIRM=1)
endif()

option(ENABLE_POWER_ON_RESET "Enable/disable power cycle on reset" ON)
if(ENABLE_POWER_ON_RESET)
    add_definitions(-DENABLE_POWER_ON_RESET=1)
    message(STATUS "Power cycle on reset: \t enabled")
else()
    add_definitions(-DENABLE_POWER_ON_RESET=0)
    message(STATUS "Power cycle on reset: \t disabled")
endif()

option(ENABLE_OATH_APP "Enable/disable OATH application" ON)
if(ENABLE_OATH_APP)
    add_definitions(-DENABLE_OATH_APP=1)
    message(STATUS "OATH Application: \t\t enabled")
else()
    add_definitions(-DENABLE_OATH_APP=0)
    message(STATUS "OATH Application: \t\t disabled")
endif()

option(ENABLE_OTP_APP "Enable/disable OTP application" ON)
if(ENABLE_OTP_APP)
    add_definitions(-DENABLE_OTP_APP=1)
    message(STATUS "OTP Application: \t\t enabled")
else()
    add_definitions(-DENABLE_OTP_APP=0)
    message(STATUS "OTP Application: \t\t disabled")
endif()

if(ENABLE_OTP_APP OR ENABLE_OATH_APP)
    set(USB_ITF_CCID 1)
    set(USB_ITF_WCID 1)
else()
    set(USB_ITF_CCID 0)
endif()

set(USB_ITF_HID 1)
include(pico-keys-sdk/pico_keys_sdk_import.cmake)

if(NOT ESP_PLATFORM)
    set(SOURCES ${PICO_KEYS_SOURCES})
endif()

list(APPEND SOURCES
    ${CMAKE_CURRENT_LIST_DIR}/src/fido2/files.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-fido/src/fido/fido.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-fido/src/fido/kek.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-fido/src/fido/cmd_register.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-fido/src/fido/cmd_authenticate.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-fido/src/fido/cmd_version.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-fido/src/fido/cbor.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-fido/src/fido/cbor_reset.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-fido/src/fido/cbor_get_info.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-fido/src/fido/cbor_make_credential.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-fido/src/fido/known_apps.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-fido/src/fido/cbor_client_pin.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-fido/src/fido/credential.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-fido/src/fido/cbor_get_assertion.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-fido/src/fido/cbor_selection.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-fido/src/fido/cbor_cred_mgmt.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-fido/src/fido/cbor_config.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-fido/src/fido/cbor_vendor.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-fido/src/fido/cbor_large_blobs.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-fido/src/fido/management.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-fido/src/fido/defs.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-openpgp/src/openpgp/openpgp.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-openpgp/src/openpgp/piv.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-openpgp/src/openpgp/cmd_select.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-openpgp/src/openpgp/cmd_get_data.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-openpgp/src/openpgp/cmd_verify.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-openpgp/src/openpgp/cmd_put_data.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-openpgp/src/openpgp/cmd_select_data.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-openpgp/src/openpgp/cmd_import_data.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-openpgp/src/openpgp/cmd_version.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-openpgp/src/openpgp/cmd_change_pin.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-openpgp/src/openpgp/cmd_mse.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-openpgp/src/openpgp/cmd_internal_aut.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-openpgp/src/openpgp/cmd_challenge.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-openpgp/src/openpgp/cmd_activate_file.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-openpgp/src/openpgp/cmd_terminate_df.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-openpgp/src/openpgp/cmd_pso.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-openpgp/src/openpgp/cmd_keypair_gen.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-openpgp/src/openpgp/cmd_reset_retry.c
    ${CMAKE_CURRENT_LIST_DIR}/pico-openpgp/src/openpgp/do.c
)
if(ENABLE_OATH_APP)
    list(APPEND SOURCES
        ${CMAKE_CURRENT_LIST_DIR}/pico-fido/src/fido/oath.c
    )
endif()
if(ENABLE_OTP_APP)
    list(APPEND SOURCES
        ${CMAKE_CURRENT_LIST_DIR}/pico-fido/src/fido/otp.c
    )
endif()
if(SHIELD_UI)
    list(APPEND SOURCES
        ${CMAKE_CURRENT_LIST_DIR}/src/shield/shield_gfx.c
        ${CMAKE_CURRENT_LIST_DIR}/src/shield/shield_ui.c
        ${CMAKE_CURRENT_LIST_DIR}/src/shield/shield_hw.c
        ${SHIELD_GENERATED_DIR}/shield_brand.c
        ${SHIELD_GENERATED_DIR}/shield_fonts.c
        ${SHIELD_GENERATED_DIR}/shield_emblem.c
    )
endif()

SET_VERSION(ver_major ver_minor "${CMAKE_CURRENT_LIST_DIR}/pico-fido/src/fido/version.h" 1)
if(ESP_PLATFORM)
    project(pico_fido2)
endif()
set(INCLUDES ${INCLUDES}
    ${CMAKE_CURRENT_LIST_DIR}/pico-fido/src/fido
    ${CMAKE_CURRENT_LIST_DIR}/pico-fido/src
    ${CMAKE_CURRENT_LIST_DIR}/pico-openpgp/src/openpgp
    ${CMAKE_CURRENT_LIST_DIR}/pico-openpgp/src
)
if(SHIELD_UI)
    list(APPEND INCLUDES
        ${CMAKE_CURRENT_LIST_DIR}/src/shield
        ${SHIELD_GENERATED_DIR}
    )
endif()
if(NOT ESP_PLATFORM)
    target_sources(pico_fido2 PUBLIC ${SOURCES})
    target_include_directories(pico_fido2 PUBLIC ${INCLUDES})

    target_compile_options(pico_fido2 PUBLIC
        -Wall
    )
    if(NOT MSVC)
        target_compile_options(pico_fido2 PUBLIC
            -Werror
        )

        # Suppress use-after-free warning for cross-compilers
        string(FIND "${CMAKE_C_COMPILER}" ":" COMPILER_COLON)
        if(${COMPILER_COLON} GREATER_EQUAL 0)
            target_compile_options(pico_fido2 PUBLIC
                -Wno-error=use-after-free
            )
        endif()
    endif()

    if(ENABLE_EMULATION)
        if(NOT MSVC)
            target_compile_options(pico_fido2 PUBLIC
                -fdata-sections
                -ffunction-sections
            )
        endif()
        if(APPLE)
            target_link_options(pico_fido2 PUBLIC
                -Wl,-dead_strip
            )
        else()
            target_link_options(pico_fido2 PUBLIC
                -Wl,--gc-sections
            )
        endif()
        target_link_libraries(pico_fido2 PRIVATE mbedtls tinycbor pthread m)
    else()
        target_link_libraries(pico_fido2 PRIVATE pico_keys_sdk pico_stdlib pico_multicore hardware_flash hardware_sync hardware_adc pico_unique_id pico_aon_timer tinyusb_device tinyusb_board)
        if(SHIELD_UI)
            target_link_libraries(pico_fido2 PRIVATE hardware_spi hardware_pwm hardware_gpio)
        endif()
        pico_add_extra_outputs(${CMAKE_PROJECT_NAME})
    endif()
endif()
