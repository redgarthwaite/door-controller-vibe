/*
 * ws_client.c — WebSocket client streaming presence data
 *
 * Sends JSON messages at ≥10 Hz:
 *   {"seq":N,"timestamp":T,"distance_cm":D,"target_state":"S","energy":E,"fw_version":"V"}
 *
 * Reconnects automatically on disconnect with configurable backoff.
 */
#include "ws_client.h"
#include "app_events.h"

#include "esp_websocket_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "ws";

extern const uint8_t ca_crt_start[] asm("_binary_ca_crt_start");
extern const uint8_t ca_crt_end[]   asm("_binary_ca_crt_end");

static esp_websocket_client_handle_t s_ws = NULL;
static volatile bool s_connected = false;

/* ------------------------------------------------------------------ */
static const char *target_state_str(uint8_t state)
{
    switch (state) {
        case 0: return "none";
        case 1: return "moving";
        case 2: return "stationary";
        case 3: return "both";
        default: return "unknown";
    }
}

/* ------------------------------------------------------------------ */
static void ws_event_handler(void *arg, esp_event_base_t base,
                             int32_t event_id, void *event_data)
{
    switch (event_id) {
        case WEBSOCKET_EVENT_CONNECTED:
            ESP_LOGI(TAG, "WebSocket connected");
            s_connected = true;
            break;
        case WEBSOCKET_EVENT_DISCONNECTED:
            ESP_LOGW(TAG, "WebSocket disconnected");
            s_connected = false;
            break;
        case WEBSOCKET_EVENT_ERROR:
            ESP_LOGW(TAG, "WebSocket error");
            s_connected = false;
            break;
        default:
            break;
    }
}

/* ------------------------------------------------------------------ */
void ws_task(void *arg)
{
    (void)arg;

    /* Wait for Wi-Fi */
    xEventGroupWaitBits(wifi_event_group, WIFI_CONNECTED_BIT,
                        pdFALSE, pdTRUE, portMAX_DELAY);

    esp_websocket_client_config_t ws_cfg = {
        .uri                = CONFIG_DOOR_WS_URI,
        .cert_pem           = (const char *)ca_crt_start,
        .skip_cert_common_name_check = true,
        /* IDF 4.3 has no reconnect_timeout_ms field: auto-reconnect uses a
         * fixed 10 s delay (WEBSOCKET_RECONNECT_TIMEOUT_MS), so
         * CONFIG_DOOR_WS_RECONNECT_MS is not applied on this IDF version. */
        .disable_auto_reconnect = false,
    };

    s_ws = esp_websocket_client_init(&ws_cfg);
    esp_websocket_register_events(s_ws, WEBSOCKET_EVENT_ANY,
                                  ws_event_handler, NULL);
    esp_websocket_client_start(s_ws);

    ESP_LOGI(TAG, "WebSocket client started → %s", CONFIG_DOOR_WS_URI);

    uint32_t seq = 0;
    char json_buf[256];

    for (;;) {
        presence_data_t pd;

        /* Block up to 100 ms for new presence data */
        if (xQueueReceive(presence_queue, &pd, pdMS_TO_TICKS(100)) == pdTRUE) {
            if (!s_connected) continue;

            seq++;
            int len = snprintf(json_buf, sizeof(json_buf),
                "{\"seq\":%u,\"timestamp\":%lld,\"distance_cm\":%u,"
                "\"target_state\":\"%s\",\"energy\":%u,\"fw_version\":\"%s\"}",
                seq, pd.timestamp_ms, pd.distance_cm,
                target_state_str(pd.target_state), pd.energy,
                g_fw_version);

            if (len > 0 && len < (int)sizeof(json_buf)) {
                esp_websocket_client_send_text(s_ws, json_buf, len,
                                               pdMS_TO_TICKS(200));
            }
        }
    }
}
