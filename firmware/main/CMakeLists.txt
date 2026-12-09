# Main component CMakeLists.txt for Door Controller firmware

# Paths to MCUboot / Lab-Project sources
# CMAKE_CURRENT_LIST_DIR may resolve through the junction (app/main/ inside
# Lab-Project) or as the real path (firmware/main/).  Try both.
if(NOT DEFINED MCUBOOT_DIR)
    get_filename_component(_MCU_A "${CMAKE_CURRENT_LIST_DIR}/../../../../../lib/mcuboot" ABSOLUTE)
    get_filename_component(_MCU_B "${CMAKE_CURRENT_LIST_DIR}/../../Lab-Project-FreeRTOS-MCUBoot/lib/mcuboot" ABSOLUTE)
    if(IS_DIRECTORY "${_MCU_A}")
        set(MCUBOOT_DIR "${_MCU_A}")
    elseif(IS_DIRECTORY "${_MCU_B}")
        set(MCUBOOT_DIR "${_MCU_B}")
    else()
        message(FATAL_ERROR "Cannot find mcuboot at ${_MCU_A} or ${_MCU_B}")
    endif()
endif()
if(NOT DEFINED BOOTLOADER_PORT_DIR)
    get_filename_component(_PORT_A "${CMAKE_CURRENT_LIST_DIR}/../../../../../port/espressif/src" ABSOLUTE)
    get_filename_component(_PORT_B "${CMAKE_CURRENT_LIST_DIR}/../../Lab-Project-FreeRTOS-MCUBoot/port/espressif/src" ABSOLUTE)
    if(IS_DIRECTORY "${_PORT_A}")
        set(BOOTLOADER_PORT_DIR "${_PORT_A}")
    elseif(IS_DIRECTORY "${_PORT_B}")
        set(BOOTLOADER_PORT_DIR "${_PORT_B}")
    else()
        message(FATAL_ERROR "Cannot find bootloader port at ${_PORT_A} or ${_PORT_B}")
    endif()
endif()

set(BOOTLOADER_DIR ${MCUBOOT_DIR}/boot/freertos/include)

idf_component_register(
    SRCS
        "start.c"
        "main.c"
        "wifi_manager.c"
        "presence_sensor.c"
        "nfc_reader.c"
        "ws_client.c"
        "mqtt_task.c"
        "door_lock.c"
        "${BOOTLOADER_PORT_DIR}/boot_wdt_port.c"
        "${MCUBOOT_DIR}/boot/bootutil/src/bootutil_public.c"
        "${MCUBOOT_DIR}/boot/espressif/port/esp_mcuboot.c"
    INCLUDE_DIRS
        "."
        "${BOOTLOADER_DIR}"
        "${MCUBOOT_DIR}/boot/bootutil/include"
        "${IDF_PATH}/components/bootloader_support/include_bootloader"
        "${IDF_PATH}/components/esp_system/port/include"
    EMBED_TXTFILES
        "${PROJECT_DIR}/certs/ca.crt"
    # No REQUIRES: like the lab project's app, main depends on all components
    # (start.c needs bootloader_support, esp_system private headers, hal, ...)
)

# Read bootloader.conf and inject as compile definitions
if(NOT DEFINED MCUBOOT_CONFIG_FILE)
    set(MCUBOOT_CONFIG_FILE "${CMAKE_CURRENT_LIST_DIR}/../../bootloader/bootloader.conf")
endif()

if(EXISTS "${MCUBOOT_CONFIG_FILE}")
    file(STRINGS ${MCUBOOT_CONFIG_FILE} BOOTLOADER_CONF)
    foreach(config ${BOOTLOADER_CONF})
        if(NOT (${config} MATCHES "^#"))
            string(REGEX REPLACE "^[ ]+" "" config ${config})
            string(REGEX MATCH "^[^=]+" CONFIG_NAME ${config})
            string(REPLACE "${CONFIG_NAME}=" "" CONFIG_VALUE ${config})
            target_compile_definitions(${COMPONENT_LIB} PUBLIC ${CONFIG_NAME}=${CONFIG_VALUE})
        endif()
    endforeach()
endif()
