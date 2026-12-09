/*
 * presence_sensor.c — LD2410C mmWave radar driver (binary protocol)
 *
 * Frame format (LD2410C engineering / basic mode):
 *   Header:  F4 F3 F2 F1
 *   Length:  2 bytes LE (payload length including data-type + head + tail overhead)
 *   Data type: 0x02 = target data report (basic), 0x01 = engineering
 *   Head:    0xAA
 *   Data (after the 0xAA head byte):
 *     [0] target state: 0x00=no target, 0x01=moving, 0x02=stationary, 0x03=both
 *     [1-2] moving target distance (cm, LE)
 *     [3]   moving target energy (0-100)
 *     [4-5] stationary target distance (cm, LE)
 *     [6]   stationary target energy (0-100)
 *     [7-8] detection distance (cm, LE)
 *   Tail 0x55, check byte 0x00
 *   Tail:   F8 F7 F6 F5
 */
#include "presence_sensor.h"
#include "app_events.h"

#include "driver/uart.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <string.h>

static const char *TAG = "ld2410";

#define LD_UART_NUM     CONFIG_DOOR_LD2410_UART_NUM
#define LD_TX_PIN       CONFIG_DOOR_LD2410_TX_PIN
#define LD_RX_PIN       CONFIG_DOOR_LD2410_RX_PIN
#define LD_BAUD         CONFIG_DOOR_LD2410_BAUD

#define RX_BUF_SIZE     256

/* Frame markers */
static const uint8_t FRAME_HEADER[] = {0xF4, 0xF3, 0xF2, 0xF1};
static const uint8_t FRAME_TAIL[]   = {0xF8, 0xF7, 0xF6, 0xF5};

/* ------------------------------------------------------------------ */
static void uart_init(void)
{
    const uart_config_t cfg = {
        .baud_rate  = LD_BAUD,
        .data_bits  = UART_DATA_8_BITS,
        .parity     = UART_PARITY_DISABLE,
        .stop_bits  = UART_STOP_BITS_1,
        .flow_ctrl  = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_APB,
    };
    ESP_ERROR_CHECK(uart_param_config(LD_UART_NUM, &cfg));
    ESP_ERROR_CHECK(uart_set_pin(LD_UART_NUM, LD_TX_PIN, LD_RX_PIN,
                                 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    ESP_ERROR_CHECK(uart_driver_install(LD_UART_NUM, RX_BUF_SIZE * 2,
                                        0, 0, NULL, 0));
    ESP_LOGI(TAG, "UART%d initialised (TX=%d RX=%d baud=%d)",
             LD_UART_NUM, LD_TX_PIN, LD_RX_PIN, LD_BAUD);
}

/* Diagnostics, logged every 10 s */
static uint32_t s_bytes, s_frames, s_bad, s_other;
static uint8_t  s_last_state;
static uint16_t s_last_dist;

/* ------------------------------------------------------------------ */
void presence_task(void *arg)
{
    (void)arg;
    uart_init();

    uint8_t  buf[RX_BUF_SIZE];
    uint8_t  frame[64];
    int      frame_pos = 0;
    bool     synced    = false;

    ESP_LOGI(TAG, "Presence task started");

    int64_t next_stats = esp_timer_get_time() + 10000000;
    for (;;) {
        int len = uart_read_bytes(LD_UART_NUM, buf, sizeof(buf),
                                  pdMS_TO_TICKS(50));
        if (esp_timer_get_time() >= next_stats) {
            next_stats += 10000000;
            if (s_bytes == 0) {
                ESP_LOGW(TAG, "No data from LD2410C on RX=GPIO%d - check wiring "
                              "(sensor TX -> GPIO%d, sensor RX -> GPIO%d, 5V, GND)",
                         LD_RX_PIN, LD_RX_PIN, LD_TX_PIN);
            } else {
                ESP_LOGI(TAG, "10s: %u bytes, %u reports, %u bad, %u other; "
                              "last state=%u dist=%ucm",
                         s_bytes, s_frames, s_bad, s_other, s_last_state, s_last_dist);
            }
            s_bytes = s_frames = s_bad = s_other = 0;
        }
        if (len <= 0) continue;
        s_bytes += len;

        for (int i = 0; i < len; i++) {
            if (!synced) {
                /* Accumulate bytes looking for header */
                if (frame_pos < 4) {
                    frame[frame_pos++] = buf[i];
                    if (frame_pos == 4) {
                        if (memcmp(frame, FRAME_HEADER, 4) == 0) {
                            synced = true;
                            /* keep header in frame */
                        } else {
                            /* Slide: drop first byte, shift rest */
                            memmove(frame, frame + 1, 3);
                            frame_pos = 3;
                        }
                    }
                }
                continue;
            }

            /* Synced — accumulate the rest of the frame */
            if (frame_pos < (int)sizeof(frame)) {
                frame[frame_pos++] = buf[i];
            } else {
                /* Frame too long — resync */
                synced = false;
                frame_pos = 0;
                continue;
            }

            /* Frame length is known once the 2-byte length field is in:
             * 4 header + 2 length + data_len + 4 tail. */
            if (frame_pos < 6) continue;
            uint16_t data_len = frame[4] | (frame[5] << 8);
            int total = 6 + data_len + 4;
            if (total > (int)sizeof(frame)) { synced = false; frame_pos = 0; s_bad++; continue; }
            if (frame_pos < total) continue;

            if (memcmp(&frame[total - 4], FRAME_TAIL, 4) != 0) {
                s_bad++;
            } else {
                uint8_t dtype = frame[6];
                /* frame[7] = 0xAA head; target data starts at frame[8] */
                if ((dtype == 0x02 || dtype == 0x01) && frame[7] == 0xAA && data_len >= 11) {
                    const uint8_t *d = &frame[8];
                    uint8_t  state     = d[0];
                    uint16_t mov_dist  = d[1] | (d[2] << 8);
                    uint8_t  mov_eng   = d[3];
                    uint16_t sta_dist  = d[4] | (d[5] << 8);
                    uint8_t  sta_eng   = d[6];
                    uint16_t det_dist  = d[7] | (d[8] << 8);
                    s_frames++;
                    s_last_state = state;
                    s_last_dist  = det_dist;

                    presence_data_t pd = {0};
                    pd.timestamp_ms = esp_timer_get_time() / 1000;
                    pd.target_state = state;

                    /* Pick the more relevant distance */
                    if (state == 0x01) {
                        pd.distance_cm = mov_dist;
                        pd.energy      = mov_eng;
                    } else if (state == 0x02) {
                        pd.distance_cm = sta_dist;
                        pd.energy      = sta_eng;
                    } else if (state == 0x03) {
                        /* Both — use detection distance, max energy */
                        pd.distance_cm = det_dist;
                        pd.energy      = mov_eng > sta_eng ? mov_eng : sta_eng;
                    } else {
                        pd.distance_cm = 0;
                        pd.energy      = 0;
                    }

                    /* Overwrite if queue is full (keep latest) */
                    if (xQueueSend(presence_queue, &pd, 0) == errQUEUE_FULL) {
                        presence_data_t discard;
                        xQueueReceive(presence_queue, &discard, 0);
                        xQueueSend(presence_queue, &pd, 0);
                    }
                } else {
                    s_other++;   /* e.g. command ACKs */
                }
            }

            /* Reset for next frame */
            synced    = false;
            frame_pos = 0;
        }
    }
}
