/*
 * app_events.h — Shared event group bits, queue types, and externs
 * for the Door Controller firmware.
 */
#ifndef APP_EVENTS_H
#define APP_EVENTS_H

#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include <stdint.h>

/* ------------------------------------------------------------------ */
/*  Wi-Fi event bits                                                   */
/* ------------------------------------------------------------------ */
#define WIFI_CONNECTED_BIT   BIT0
#define WIFI_FAIL_BIT        BIT1

/* ------------------------------------------------------------------ */
/*  Door command event bits (door_task waits on these)                 */
/* ------------------------------------------------------------------ */
#define DOOR_EVT_GRANT       BIT0
#define DOOR_EVT_DENY        BIT1
#define DOOR_EVT_MANUAL      BIT2   /* manual unlock from dashboard */

/* ------------------------------------------------------------------ */
/*  MQTT readiness                                                     */
/* ------------------------------------------------------------------ */
#define MQTT_CONNECTED_BIT   BIT0

/* ------------------------------------------------------------------ */
/*  Presence data pushed from sensor task to WS task                  */
/* ------------------------------------------------------------------ */
typedef struct {
    uint16_t distance_cm;       /* distance to nearest target */
    uint8_t  target_state;      /* 0=none, 1=moving, 2=stationary, 3=both */
    uint8_t  energy;            /* signal energy / strength 0-100 */
    int64_t  timestamp_ms;      /* esp_timer_get_time() / 1000 */
} presence_data_t;

/* ------------------------------------------------------------------ */
/*  Credential data pushed from NFC task to MQTT task                 */
/* ------------------------------------------------------------------ */
#define MAX_UID_LEN  10

typedef struct {
    uint8_t  uid[MAX_UID_LEN];
    uint8_t  uid_len;
    uint32_t timestamp;         /* epoch seconds (from SNTP or uptime) */
} credential_data_t;

/* ------------------------------------------------------------------ */
/*  Globals created in main.c                                          */
/* ------------------------------------------------------------------ */
extern EventGroupHandle_t wifi_event_group;
extern EventGroupHandle_t door_event_group;
extern EventGroupHandle_t mqtt_event_group;

extern QueueHandle_t presence_queue;    /* presence_data_t, depth 5     */
extern QueueHandle_t credential_queue;  /* credential_data_t, depth 4   */

/* Unlock time (seconds) set by the most recent grant message */
extern volatile int32_t g_unlock_time_s;

/* Firmware version string read from MCUboot image header */
extern char g_fw_version[16];

#endif /* APP_EVENTS_H */
