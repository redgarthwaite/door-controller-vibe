/*
 * door_lock.c — Door strike (LED) control
 *
 * On GRANT / MANUAL:  LED on for unlock_time seconds, publish state.
 * On DENY:            Blink LED 3× quickly, stay locked.
 */
#include "door_lock.h"
#include "mqtt_task.h"
#include "app_events.h"

#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include <stdio.h>

static const char *TAG = "door";

#define LED_PIN  CONFIG_DOOR_LED_PIN

static void led_on(void)  { gpio_set_level(LED_PIN, 1); }
static void led_off(void) { gpio_set_level(LED_PIN, 0); }

/* ------------------------------------------------------------------ */
static void publish_locked(void)
{
    mqtt_publish_door_state("{\"state\":\"locked\"}");
}

static void publish_unlocked(int remaining)
{
    char buf[64];
    snprintf(buf, sizeof(buf),
             "{\"state\":\"unlocked\",\"remaining\":%d}", remaining);
    mqtt_publish_door_state(buf);
}

/* ------------------------------------------------------------------ */
static void do_unlock(int seconds)
{
    ESP_LOGI(TAG, "UNLOCKED for %d s", seconds);
    led_on();
    publish_unlocked(seconds);

    for (int t = seconds; t > 0; t--) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (t > 1) {
            publish_unlocked(t - 1);
        }
    }

    led_off();
    publish_locked();
    ESP_LOGI(TAG, "LOCKED");
}

static void do_deny(void)
{
    ESP_LOGI(TAG, "DENIED — blink");
    for (int i = 0; i < 3; i++) {
        led_on();
        vTaskDelay(pdMS_TO_TICKS(100));
        led_off();
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

/* ------------------------------------------------------------------ */
void door_task(void *arg)
{
    (void)arg;

    /* Configure LED pin */
    gpio_config_t io = {
        .pin_bit_mask = (1ULL << LED_PIN),
        .mode         = GPIO_MODE_OUTPUT,
    };
    gpio_config(&io);
    led_off();

    ESP_LOGI(TAG, "Door task started (LED GPIO %d)", LED_PIN);

    for (;;) {
        EventBits_t bits = xEventGroupWaitBits(
            door_event_group,
            DOOR_EVT_GRANT | DOOR_EVT_DENY | DOOR_EVT_MANUAL,
            pdTRUE,     /* clear on exit */
            pdFALSE,    /* any bit */
            portMAX_DELAY);

        if (bits & (DOOR_EVT_GRANT | DOOR_EVT_MANUAL)) {
            do_unlock((int)g_unlock_time_s);
        }
        if (bits & DOOR_EVT_DENY) {
            do_deny();
        }
    }
}
