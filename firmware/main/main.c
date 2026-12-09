/*
 * main.c — Door Controller firmware entry point
 *
 * Initialises NVS, Wi-Fi, event groups, queues, reads the MCUboot
 * image header for version info, confirms the image, and starts
 * all FreeRTOS tasks.
 */
#include <stdio.h>
#include <string.h>

#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "esp_system.h"
#include "esp_log.h"
#include "esp_event.h"
#include "nvs_flash.h"

/* MCUboot */
#include "bootutil/bootutil_public.h"
#include "bootutil/image.h"

/* Application modules */
#include "app_events.h"
#include "wifi_manager.h"
#include "presence_sensor.h"
#include "nfc_reader.h"
#include "ws_client.h"
#include "mqtt_task.h"
#include "door_lock.h"

static const char *TAG = "main";

/* ------------------------------------------------------------------ */
/*  Globals declared in app_events.h                                   */
/* ------------------------------------------------------------------ */
EventGroupHandle_t wifi_event_group  = NULL;
EventGroupHandle_t door_event_group  = NULL;
EventGroupHandle_t mqtt_event_group  = NULL;

QueueHandle_t presence_queue   = NULL;
QueueHandle_t credential_queue = NULL;

volatile int32_t g_unlock_time_s = CONFIG_DOOR_DEFAULT_UNLOCK_TIME;

char g_fw_version[16] = "0.0.0";

/* ------------------------------------------------------------------ */
/*  Read firmware version from MCUboot image header                    */
/* ------------------------------------------------------------------ */
static bool read_image_header(struct image_header *hdr)
{
    const struct flash_area *fa;
    if (flash_area_open(1 /* primary slot */, &fa) != 0) {
        return false;
    }
    flash_area_read(fa, 0, hdr, sizeof(*hdr));
    flash_area_close(fa);
    return true;
}

/* ------------------------------------------------------------------ */
/*  app_main                                                           */
/* ------------------------------------------------------------------ */
void app_main(void)
{
    ESP_LOGI(TAG, "=== Door Controller Firmware ===");

    /* ---- Confirm MCUboot image (prevents rollback) ---- */
    boot_set_confirmed();

    /* ---- Read firmware version from image header ---- */
    struct image_header ih = {0};
    if (read_image_header(&ih)) {
        snprintf(g_fw_version, sizeof(g_fw_version), "%u.%u.%u",
                 ih.ih_ver.iv_major,
                 ih.ih_ver.iv_minor,
                 ih.ih_ver.iv_revision);
    }
    ESP_LOGI(TAG, "Firmware version: %s", g_fw_version);

    /* ---- NVS ---- */
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES ||
        ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    /* ---- Default event loop ---- */
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    /* ---- Event groups ---- */
    wifi_event_group = xEventGroupCreate();
    door_event_group = xEventGroupCreate();
    mqtt_event_group = xEventGroupCreate();

    /* ---- Queues ---- */
    presence_queue   = xQueueCreate(5, sizeof(presence_data_t));
    credential_queue = xQueueCreate(4, sizeof(credential_data_t));

    /* ---- Wi-Fi ---- */
    wifi_manager_init();

    /* ---- Tasks ---- */
    /*                           Function            Name        Stack   Param Priority */
    xTaskCreate(presence_task,      "presence",   4096, NULL, 5, NULL);
    xTaskCreate(nfc_task,           "nfc",        4096, NULL, 5, NULL);
    xTaskCreate(ws_task,            "ws_client",  4096, NULL, 4, NULL);
    xTaskCreate(mqtt_client_task,   "mqtt",       4096, NULL, 4, NULL);
    xTaskCreate(door_task,          "door",       2048, NULL, 6, NULL);

    ESP_LOGI(TAG, "All tasks started");
}
