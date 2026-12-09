# Door Controller Firmware - Top-level CMakeLists.txt
# Compatible with Lab-Project-FreeRTOS-MCUBoot build system
cmake_minimum_required(VERSION 3.5)

set(PYTHON_DEPS_CHECKED 1)
set(ESP_PLATFORM 1)
set(IDF_TARGET esp32)
set(CCACHE_ENABLE 0)
set(MCUBOOT_IMAGE 1)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(door_controller)

# --- MCUboot integration paths (relative to Lab-Project-FreeRTOS-MCUBoot root) ---
# These are set by the top-level build; override if building standalone.
if(NOT DEFINED MCUBOOT_DIR)
    set(MCUBOOT_DIR "${CMAKE_CURRENT_LIST_DIR}/../../../../lib/mcuboot")
endif()
if(NOT DEFINED BOOTLOADER_PORT_DIR)
    set(BOOTLOADER_PORT_DIR "${CMAKE_CURRENT_LIST_DIR}/../../../../port/espressif/src")
endif()

set(BOOTLOADER_DIR ${MCUBOOT_DIR}/boot/freertos/include)
set(IMGTOOL python ${MCUBOOT_DIR}/scripts/imgtool.py)
set(ESPTOOL python ${IDF_PATH}/components/esptool_py/esptool/esptool.py)

set(MCUBOOT_APP mcuboot-app)

if(NOT DEFINED APP_VERSION)
    set(APP_VERSION 1.0.0)
endif()

if(NOT DEFINED PRIMARY_SLOT_ADDRESS)
    set(PRIMARY_SLOT_ADDRESS 0x20000)
endif()

if(NOT DEFINED SECONDARY_SLOT_ADDRESS)
    set(SECONDARY_SLOT_ADDRESS 0x120000)
endif()

if(NOT DEFINED IMAGE_SLOT_SIZE)
    set(IMAGE_SLOT_SIZE 0x100000)
endif()

if(DEFINED SIGNING_SCHEME)
    if(NOT SIGNING_SCHEME MATCHES "ecdsa-p256" AND
       NOT SIGNING_SCHEME MATCHES "rsa-2048" AND
       NOT SIGNING_SCHEME MATCHES "rsa-3072")
        message(FATAL_ERROR "Valid SIGNING_SCHEME: {ecdsa-p256, rsa-2048, rsa-3072}")
    endif()
    if(NOT DEFINED KEY_PATH OR NOT KEY_PATH MATCHES "^.*\\.pem$")
        message(FATAL_ERROR "KEY_PATH must point to the same .pem key used to build MCUBoot")
    else()
        get_filename_component(KEY_PATH "${KEY_PATH}" REALPATH BASE_DIR "${BUILD_DIR}/..")
    endif()
    message(STATUS "MCUBoot app signing scheme: ${SIGNING_SCHEME}")
    message(STATUS "MCUBoot app signing key:    ${KEY_PATH}")
else()
    message(STATUS "MCUBoot app not configured for signing")
endif()

message(STATUS "MCUBoot app version:        ${APP_VERSION}")
message(STATUS "MCUBoot app slot[0] address: ${PRIMARY_SLOT_ADDRESS}")
message(STATUS "MCUBoot app slot[1] address: ${SECONDARY_SLOT_ADDRESS}")
message(STATUS "MCUBoot app slot size:       ${IMAGE_SLOT_SIZE}")

# --- imgtool sign target ---
if(DEFINED SIGNING_SCHEME)
    add_custom_command(OUTPUT ${BUILD_DIR}/${MCUBOOT_APP}.bin
        COMMAND ${IMGTOOL} sign
            --key ${KEY_PATH} --pad --header-size 32 --align 4
            --version ${APP_VERSION} --slot-size ${IMAGE_SLOT_SIZE}
            ${BUILD_DIR}/door_controller.bin ${BUILD_DIR}/${MCUBOOT_APP}.bin
        WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}
        DEPENDS ${BUILD_DIR}/door_controller.bin ${KEY_PATH}
        COMMENT "Signing MCUBoot image: ${BUILD_DIR}/${MCUBOOT_APP}.bin"
        VERBATIM
    )
else()
    add_custom_command(OUTPUT ${BUILD_DIR}/${MCUBOOT_APP}.bin
        COMMAND ${IMGTOOL} sign
            --pad --header-size 32 --align 4
            --version ${APP_VERSION} --slot-size ${IMAGE_SLOT_SIZE}
            ${BUILD_DIR}/door_controller.bin ${BUILD_DIR}/${MCUBOOT_APP}.bin
        WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}
        DEPENDS ${BUILD_DIR}/door_controller.bin
        COMMENT "Formatting unsigned MCUBoot image: ${BUILD_DIR}/${MCUBOOT_APP}.bin"
        VERBATIM
    )
endif()
add_custom_target(mcuboot-app DEPENDS ${BUILD_DIR}/${MCUBOOT_APP}.bin)

# --- Flash to primary slot ---
add_custom_command(OUTPUT ${BUILD_DIR}/flash-stamp.txt
    COMMAND ${ESPTOOL} -p $ENV{ESPPORT} -b 921600
        --before default_reset --after hard_reset --chip esp32
        write_flash --flash_mode dio --flash_size detect --flash_freq 40m
        ${PRIMARY_SLOT_ADDRESS} ${BUILD_DIR}/${MCUBOOT_APP}.bin
    COMMAND ${CMAKE_COMMAND} -E touch ${BUILD_DIR}/flash-stamp.txt
    WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}
    DEPENDS ${BUILD_DIR}/${MCUBOOT_APP}.bin
    COMMENT "Flashing MCUBoot image at ${PRIMARY_SLOT_ADDRESS}"
    VERBATIM
)
add_custom_target(mcuboot-app-flash DEPENDS ${BUILD_DIR}/flash-stamp.txt)

# --- Flash to secondary slot (upgrade) ---
add_custom_command(OUTPUT ${BUILD_DIR}/upgrade-stamp.txt
    COMMAND ${ESPTOOL} -p $ENV{ESPPORT} -b 921600
        --before default_reset --after hard_reset --chip esp32
        write_flash --flash_mode dio --flash_size detect --flash_freq 40m
        ${SECONDARY_SLOT_ADDRESS} ${BUILD_DIR}/${MCUBOOT_APP}.bin
    COMMAND ${CMAKE_COMMAND} -E touch ${BUILD_DIR}/upgrade-stamp.txt
    WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}
    DEPENDS ${BUILD_DIR}/${MCUBOOT_APP}.bin
    COMMENT "Upgrading MCUBoot image at ${SECONDARY_SLOT_ADDRESS}"
    VERBATIM
)
add_custom_target(mcuboot-app-upgrade DEPENDS ${BUILD_DIR}/upgrade-stamp.txt)
