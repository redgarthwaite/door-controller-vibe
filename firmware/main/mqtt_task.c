/*
 * mqtt_task.c — MQTT client
 *
 * Topics:
 *   door/status       — "online" retained, LWT "offline"
 *   door/credential   — {"uid":"…","timestamp":…}
 *   door/command       — subscribe: {"action":"grant","unlock_time":5} or {"action":"deny"}
 *   door/state         — {"state":"locked"} or {"state":"unlocked","remaining":N}
 */
#include "mqtt_task.h"
#include "app_events.h"

#include "mqtt_client.h"
#include "esp_log.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <string.h>
#include <stdio.h>

static const char *TAG = "mqtt";

extern const uint8_t ca_crt_start[] asm("_binary_ca_crt_start");
extern const uint8_t ca_crt_end[]   asm("_binary_ca_crt_end");

static esp_mqtt_client_handle_t s_mqtt = NULL;
static SemaphoreHandle_t s_mqtt_mutex  = NULL;

/* ------------------------------------------------------------------ */
/*  Helpers                                                            */
/* ------------------------------------------------------------------ */

static void uid_to_hex(const uint8_t *uid, uint8_t len, char *out, size_t out_sz)
{
    size_t pos = 0;
    for (int i = 0; i < len && pos + 2 < out_sz; i++) {
        pos += snprintf(out + pos, out_sz - pos, "%02X", uid[i]);
    }
}

/* ------------------------------------------------------------------ */
/*  Incoming command handler                                           */
/* ------------------------------------------------------------------ */

static void handle_command(const char *data, int data_len)
{
    cJSON *root = cJSON_ParseWithLength(data, data_len);
    if (!root) {
        ESP_LOGW(TAG, "Bad JSON on command topic");
        return;
    }

    cJSON *action = cJSON_GetObjectItem(root, "action");
    if (!action || !cJSON_IsString(action)) {
        cJSON_Delete(root);
        return;
    }

    if (strcmp(action->valuestring, "grant") == 0) {
        cJSON *ut = cJSON_GetObjectItem(root, "unlock_time");
        if (ut && cJSON_IsNumber(ut)) {
            g_unlock_time_s = ut->valueint;
        } else {
            g_unlock_time_s = CONFIG_DOOR_DEFAULT_UNLOCK_TIME;
        }
        ESP_LOGI(TAG, "GRANT (unlock %ds)", (int)g_unlock_time_s);
        xEventGroupSetBits(door_event_group, DOOR_EVT_GRANT);
    } else if (strcmp(action->valuestring, "deny") == 0) {
        ESP_LOGI(TAG, "DENY");
        xEventGroupSetBits(door_event_group, DOOR_EVT_DENY);
    } else if (strcmp(action->valuestring, "manual_unlock") == 0) {
        cJSON *ut = cJSON_GetObjectItem(root, "unlock_time");
        g_unlock_time_s = (ut && cJSON_IsNumber(ut)) ? ut->valueint
                                                      : CONFIG_DOOR_DEFAULT_UNLOCK_TIME;
        ESP_LOGI(TAG, "MANUAL UNLOCK (%ds)", (int)g_unlock_time_s);
        xEventGroupSetBits(door_event_group, DOOR_EVT_MANUAL);
    }

    cJSON_Delete(root);
}

/* ------------------------------------------------------------------ */
/*  MQTT event handler                                                 */
/* ------------------------------------------------------------------ */

static void mqtt_event_handler(void *arg, esp_event_base_t base,
                               int32_t event_id, void *event_data)
{
    esp_mqtt_event_handle_t event = (esp_mqtt_event_handle_t)event_data;

    switch (event->event_id) {
        case MQTT_EVENT_CONNECTED:
            ESP_LOGI(TAG, "MQTT connected");
            xEventGroupSetBits(mqtt_event_group, MQTT_CONNECTED_BIT);

            /* Publish online status (retained) */
            esp_mqtt_client_publish(s_mqtt, CONFIG_DOOR_MQTT_TOPIC_STATUS,
                                    "online", 0, 1, 1);
            /* Publish initial door state */
            mqtt_publish_door_state("{\"state\":\"locked\"}");

            /* Subscribe to command topic */
            esp_mqtt_client_subscribe(s_mqtt, CONFIG_DOOR_MQTT_TOPIC_COMMAND, 1);
            break;

        case MQTT_EVENT_DISCONNECTED:
            ESP_LOGW(TAG, "MQTT disconnected");
            xEventGroupClearBits(mqtt_event_group, MQTT_CONNECTED_BIT);
            break;

        case MQTT_EVENT_DATA:
            if (event->topic_len > 0 &&
                strncmp(event->topic, CONFIG_DOOR_MQTT_TOPIC_COMMAND,
                        event->topic_len) == 0) {
                handle_command(event->data, event->data_len);
            }
            break;

        case MQTT_EVENT_ERROR:
            ESP_LOGW(TAG, "MQTT error");
            break;

        default:
            break;
    }
}

/* ------------------------------------------------------------------ */
/*  Public: publish door state                                         */
/* ------------------------------------------------------------------ */

void mqtt_publish_door_state(const char *state_json)
{
    if (!s_mqtt) return;
    if (s_mqtt_mutex) xSemaphoreTake(s_mqtt_mutex, portMAX_DELAY);

    esp_mqtt_client_publish(s_mqtt, CONFIG_DOOR_MQTT_TOPIC_STATE,
                            state_json, 0, 1, 0);

    if (s_mqtt_mutex) xSemaphoreGive(s_mqtt_mutex);
}

/* ------------------------------------------------------------------ */
/*  Task                                                               */
/* ------------------------------------------------------------------ */

void mqtt_client_task(void *arg)
{
    (void)arg;
    s_mqtt_mutex = xSemaphoreCreateMutex();

    /* Wait for Wi-Fi */
    xEventGroupWaitBits(wifi_event_group, WIFI_CONNECTED_BIT,
                        pdFALSE, pdTRUE, portMAX_DELAY);

    esp_mqtt_client_config_t mqtt_cfg = {
        .uri       = CONFIG_DOOR_MQTT_BROKER_URI,
        .cert_pem  = (const char *)ca_crt_start,
        .skip_cert_common_name_check = true,
        .keepalive = CONFIG_DOOR_MQTT_KEEPALIVE,
        /* Last Will and Testament */
        .lwt_topic   = CONFIG_DOOR_MQTT_TOPIC_STATUS,
        .lwt_msg     = "offline",
        .lwt_msg_len = 7,
        .lwt_qos     = 1,
        .lwt_retain  = 1,
    };

    s_mqtt = esp_mqtt_client_init(&mqtt_cfg);
    esp_mqtt_client_register_event(s_mqtt, ESP_EVENT_ANY_ID,
                                   mqtt_event_handler, NULL);
    esp_mqtt_client_start(s_mqtt);

    ESP_LOGI(TAG, "MQTT client started → %s", CONFIG_DOOR_MQTT_BROKER_URI);

    /* Publish credentials as they arrive */
    credential_data_t cred;
    char json[128];

    for (;;) {
        if (xQueueReceive(credential_queue, &cred, portMAX_DELAY) == pdTRUE) {
            /* Wait until MQTT is connected */
            xEventGroupWaitBits(mqtt_event_group, MQTT_CONNECTED_BIT,
                                pdFALSE, pdTRUE, portMAX_DELAY);

            char uid_hex[MAX_UID_LEN * 2 + 1] = {0};
            uid_to_hex(cred.uid, cred.uid_len, uid_hex, sizeof(uid_hex));

            int len = snprintf(json, sizeof(json),
                "{\"uid\":\"%s\",\"timestamp\":%u}",
                uid_hex, cred.timestamp);

            if (len > 0 && len < (int)sizeof(json)) {
                xSemaphoreTake(s_mqtt_mutex, portMAX_DELAY);
                esp_mqtt_client_publish(s_mqtt, CONFIG_DOOR_MQTT_TOPIC_CREDENTIAL,
                                        json, len, 1, 0);
                xSemaphoreGive(s_mqtt_mutex);
                ESP_LOGI(TAG, "Published credential: %s", uid_hex);
            }
        }
    }
}
