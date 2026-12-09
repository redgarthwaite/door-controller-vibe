# Main component CMakeLists.txt for Door Controller firmware

# Paths to MCUboot / Lab-Project sources
if(NOT DEFINED MCUBOOT_DIR)
    set(MCUBOOT_DIR "${CMAKE_CURRENT_LIST_DIR}/../../../../../lib/mcuboot")
endif()
if(NOT DEFINED BOOTLOADER_PORT_DIR)
    set(BOOTLOADER_PORT_DIR "${CMAKE_CURRENT_LIST_DIR}/../../../../../port/espressif/src")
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
