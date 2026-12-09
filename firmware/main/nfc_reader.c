/*
 * nfc_reader.c — PN532 I2C driver (manual frame-level implementation)
 *
 * PN532 I2C protocol summary (PN532 User Manual §6.2.4):
 *   - 7-bit address 0x24, ~20 kHz (slow on purpose, see I2C_HALF_PERIOD_US), MSB-first
 *   - The PN532 clock-stretches (holds SCL low) while it wakes up and
 *     prepares data, sometimes for longer than the ESP32 hardware I2C
 *     controller's maximum timeout (~13 ms). The controller then aborts
 *     mid-transfer and can leave the PN532 holding the bus. So this driver
 *     bit-bangs I2C on two open-drain GPIOs and simply waits for SCL to be
 *     released (up to PN532_STRETCH_TIMEOUT_US), yielding to FreeRTOS while
 *     it waits.
 *   - Write: START → addr+W → frame bytes → STOP   (no SPI DATAWRITE byte)
 *   - Read:  START → addr+R → <status byte> + frame bytes → STOP
 *            Every read begins with a status byte; bit0 = 1 means ready.
 *   - While the PN532 is busy/asleep it may NACK its address; treat that
 *     as "not ready" and poll again.
 *
 * Frame format (host-to-PN532):
 *   00 00 FF  <LEN> <LCS>  <TFI=D4> <CMD> [data…] <DCS> 00
 *   LCS = ~LEN + 1,  DCS = ~(sum of TFI..data) + 1
 *
 * We use:
 *   SAMConfiguration (0x14) — set normal mode
 *   InListPassiveTarget (0x4A) — poll for 1 ISO14443A target
 */
#include "nfc_reader.h"
#include "app_events.h"

#include "driver/gpio.h"
#include "esp_rom_sys.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

static const char *TAG = "pn532";

#define PN532_I2C_ADDR        0x24
#define PIN_SDA               CONFIG_DOOR_PN532_SDA_PIN
#define PIN_SCL               CONFIG_DOOR_PN532_SCL_PIN
/* ~20 kHz. With only the ESP32's internal ~45k pull-ups the lines take
 * several microseconds to rise; 25 us half-periods let a released line
 * settle well above the PN532's input-high threshold before it is sampled.
 * (The PN532 accepts any I2C clock up to 400 kHz.) */
#define I2C_HALF_PERIOD_US    25
#define PN532_STRETCH_TIMEOUT_US 200000  /* give up if SCL held > 200 ms */

#define PN532_PREAMBLE        0x00
#define PN532_STARTCODE1      0x00
#define PN532_STARTCODE2      0xFF
#define PN532_POSTAMBLE       0x00

#define PN532_HOST_TO_PN532   0xD4
#define PN532_PN532_TO_HOST   0xD5

/* Commands */
#define PN532_CMD_SAMCONFIGURATION     0x14
#define PN532_CMD_INLISTPASSIVETARGET  0x4A
#define PN532_CMD_GETFIRMWAREVERSION   0x02
#define PN532_CMD_RFCONFIGURATION      0x32

/* Card debounce: ignore same UID for 2 seconds */
#define DEBOUNCE_MS  2000

/* Bytes per response read: status + 00 00 FF LEN LCS + data + DCS + 00.
 * 48 covers InListPassiveTarget with a 10-byte UID plus ATS. Kept short
 * because at ~20 kHz each byte takes ~0.45 ms, and a shorter read leaves a
 * smaller window for an ESP32 reset to land mid-transfer. */
#define PN532_MAX_READ        48

/* ------------------------------------------------------------------ */
/*  Low-level bit-banged I2C (open-drain, clock-stretch tolerant)      */
/* ------------------------------------------------------------------ */

static inline void sda_set(int level) { gpio_set_level(PIN_SDA, level); }
static inline void scl_low(void)      { gpio_set_level(PIN_SCL, 0); }
static inline void half_delay(void)   { esp_rom_delay_us(I2C_HALF_PERIOD_US); }

/* Release SCL and wait until the PN532 stops stretching it. */
static bool scl_release(void)
{
    gpio_set_level(PIN_SCL, 1);
    if (gpio_get_level(PIN_SCL)) return true;
    int64_t t0 = esp_timer_get_time();
    while (!gpio_get_level(PIN_SCL)) {
        int64_t waited = esp_timer_get_time() - t0;
        if (waited > PN532_STRETCH_TIMEOUT_US) return false;
        if (waited > 1000) {
            vTaskDelay(1);          /* long stretch: yield, don't spin */
        } else {
            esp_rom_delay_us(5);
        }
    }
    return true;
}

static bool i2c_start(void)
{
    sda_set(1);
    if (!scl_release()) return false;
    half_delay();
    sda_set(0);
    half_delay();
    scl_low();
    return true;
}

static void i2c_stop(void)
{
    sda_set(0);
    half_delay();
    scl_release();
    half_delay();
    sda_set(1);
    half_delay();
}

/* Returns 0/1 for the bit, or -1 on stretch timeout. */
static int i2c_clock_bit(int out_bit)
{
    sda_set(out_bit);
    half_delay();
    if (!scl_release()) return -1;
    int in_bit = gpio_get_level(PIN_SDA);
    half_delay();
    scl_low();
    return in_bit;
}

/* Write one byte; ESP_OK on ACK, ESP_FAIL on NACK, ESP_ERR_TIMEOUT on stretch timeout. */
static esp_err_t i2c_write_byte(uint8_t byte)
{
    for (int i = 7; i >= 0; i--) {
        if (i2c_clock_bit((byte >> i) & 1) < 0) return ESP_ERR_TIMEOUT;
    }
    int ack = i2c_clock_bit(1);             /* release SDA, read ACK */
    if (ack < 0) return ESP_ERR_TIMEOUT;
    return ack == 0 ? ESP_OK : ESP_FAIL;
}

static esp_err_t i2c_read_byte(uint8_t *byte, bool ack)
{
    uint8_t v = 0;
    for (int i = 0; i < 8; i++) {
        int bit = i2c_clock_bit(1);         /* release SDA, sample */
        if (bit < 0) return ESP_ERR_TIMEOUT;
        v = (v << 1) | bit;
    }
    if (i2c_clock_bit(ack ? 0 : 1) < 0) return ESP_ERR_TIMEOUT;
    *byte = v;
    return ESP_OK;
}

/* START + address; leaves the bus mid-transaction on success. */
static esp_err_t i2c_begin(uint8_t addr, bool read)
{
    if (!i2c_start()) return ESP_ERR_TIMEOUT;
    esp_err_t err = i2c_write_byte((addr << 1) | (read ? 1 : 0));
    if (err != ESP_OK) i2c_stop();
    return err;
}

static esp_err_t i2c_write_bytes(const uint8_t *data, size_t len)
{
    esp_err_t err = i2c_begin(PN532_I2C_ADDR, false);
    if (err != ESP_OK) return err;
    for (size_t i = 0; i < len && err == ESP_OK; i++) {
        err = i2c_write_byte(data[i]);
    }
    i2c_stop();
    return err;
}

static esp_err_t i2c_read_bytes(uint8_t *data, size_t len)
{
    if (len == 0) return ESP_OK;
    esp_err_t err = i2c_begin(PN532_I2C_ADDR, true);
    if (err != ESP_OK) return err;
    for (size_t i = 0; i < len && err == ESP_OK; i++) {
        err = i2c_read_byte(&data[i], i + 1 < len);  /* NACK the last byte */
    }
    i2c_stop();
    return err;
}

/* ------------------------------------------------------------------ */
/*  PN532 frame-level helpers                                          */
/* ------------------------------------------------------------------ */

/* If the PN532 is holding an unread response (status bit0 = 1), read it
 * out. Writing a new command over an unread response makes the PN532 hang
 * with SCL held low. Note: only read a full frame when the status says
 * "ready" - long reads while not ready leave the PN532 NACKing its address.
 * Returns false on a bus error. */
static bool pn532_drain_pending(void)
{
    uint8_t status = 0;
    esp_err_t err = i2c_read_bytes(&status, 1);
    if (err != ESP_OK) return false;
    if (status & 0x01) {
        uint8_t junk[PN532_MAX_READ];
        err = i2c_read_bytes(junk, sizeof(junk));
        ESP_LOGW(TAG, "Discarded pending PN532 response (%s)", esp_err_to_name(err));
        if (err != ESP_OK) return false;
    }
    return true;
}

static void pn532_wakeup(void)
{
    /* In I2C mode the PN532 wakes on its own address; the first
     * transaction may be NACKed, so send a dummy read and wait. */
    uint8_t status = 0;
    esp_err_t err = i2c_read_bytes(&status, 1);
    ESP_LOGI(TAG, "Wake-up read: %s (status byte 0x%02X)", esp_err_to_name(err), status);
    vTaskDelay(pdMS_TO_TICKS(10));

    /* Clear what an interrupted session left: read out any pending response,
     * then send an ACK frame = "abort current command" (User Manual 6.2.1.3).
     * This cannot always rescue a PN532 interrupted mid-transfer by an
     * ESP32-only reset; the reset pin (CONFIG_DOOR_PN532_RST_PIN) does. */
    pn532_drain_pending();
    static const uint8_t ack_frame[] = {0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00};
    i2c_write_bytes(ack_frame, sizeof(ack_frame));
    vTaskDelay(pdMS_TO_TICKS(10));
    pn532_drain_pending();
}

static bool pn532_is_ready(void)
{
    uint8_t status = 0;
    if (i2c_read_bytes(&status, 1) != ESP_OK) return false;  /* NACK = busy */
    return (status & 0x01) != 0;
}

static bool pn532_wait_ready(int timeout_ms)
{
    int elapsed = 0;
    while (elapsed < timeout_ms) {
        if (pn532_is_ready()) return true;
        vTaskDelay(pdMS_TO_TICKS(10));
        elapsed += 10;
    }
    return false;
}

static bool pn532_send_command(const uint8_t *cmd, uint8_t cmd_len)
{
    /* Never write a command over an unread response (see pn532_drain_pending) */
    if (!pn532_drain_pending()) {
        ESP_LOGW(TAG, "PN532 not responding before command 0x%02X", cmd[0]);
        return false;
    }

    uint8_t frame[64];
    int pos = 0;

    uint8_t len = cmd_len + 1;  /* +1 for TFI */
    uint8_t lcs = ~len + 1;

    frame[pos++] = PN532_PREAMBLE;
    frame[pos++] = PN532_STARTCODE1;
    frame[pos++] = PN532_STARTCODE2;
    frame[pos++] = len;
    frame[pos++] = lcs;
    frame[pos++] = PN532_HOST_TO_PN532;

    uint8_t dcs = PN532_HOST_TO_PN532;
    for (int i = 0; i < cmd_len; i++) {
        frame[pos++] = cmd[i];
        dcs += cmd[i];
    }
    dcs = ~dcs + 1;
    frame[pos++] = dcs;
    frame[pos++] = PN532_POSTAMBLE;

    esp_err_t err = i2c_write_bytes(frame, pos);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "I2C write failed: %s", esp_err_to_name(err));
        return false;
    }
    return true;
}

static int pn532_read_response(uint8_t *resp, uint8_t resp_max)
{
    /* Wait for ACK */
    if (!pn532_wait_ready(1000)) {
        ESP_LOGW(TAG, "Timeout waiting for ACK");
        return -1;
    }

    /* Read status + ACK frame (00 00 FF 00 FF 00) */
    uint8_t ack[7];
    if (i2c_read_bytes(ack, sizeof(ack)) != ESP_OK) return -1;
    if (!(ack[1] == 0x00 && ack[2] == 0x00 && ack[3] == 0xFF &&
          ack[4] == 0x00 && ack[5] == 0xFF && ack[6] == 0x00)) {
        ESP_LOGW(TAG, "Bad ACK: %02X %02X %02X %02X %02X %02X",
                 ack[1], ack[2], ack[3], ack[4], ack[5], ack[6]);
        return -1;
    }

    /* Wait for response data */
    if (!pn532_wait_ready(1000)) {
        return -1;  /* No response yet (e.g. no card in field) */
    }

    /* Read status + whole frame in one transaction (I2C restarts the
     * frame on every new read, so it cannot be split like SPI). */
    uint8_t buf[PN532_MAX_READ];
    if (i2c_read_bytes(buf, sizeof(buf)) != ESP_OK) return -1;

    /* Locate start code 00 FF after the status byte */
    int i = 1;
    while (i < 4 && !(buf[i] == PN532_STARTCODE1 && buf[i + 1] == PN532_STARTCODE2)) i++;
    if (i >= 4) {
        ESP_LOGW(TAG, "No start code in response");
        return -1;
    }
    int p = i + 2;                       /* -> LEN */
    uint8_t data_len = buf[p];
    uint8_t lcs      = buf[p + 1];
    if ((uint8_t)(data_len + lcs) != 0 || data_len < 1 ||
        p + 2 + data_len + 1 > (int)sizeof(buf) ||
        buf[p + 2] != PN532_PN532_TO_HOST) {
        ESP_LOGW(TAG, "Malformed response frame");
        return -1;
    }

    /* Verify data checksum over TFI..data */
    uint8_t sum = 0;
    for (int k = 0; k < data_len; k++) sum += buf[p + 2 + k];
    if ((uint8_t)(sum + buf[p + 2 + data_len]) != 0) {
        ESP_LOGW(TAG, "Response checksum mismatch");
        return -1;
    }

    uint8_t payload_len = data_len - 1;  /* exclude TFI */
    int copy_len = payload_len < resp_max ? payload_len : resp_max;
    memcpy(resp, &buf[p + 3], copy_len);
    return copy_len;
}

/* ------------------------------------------------------------------ */
/*  PN532 high-level commands                                          */
/* ------------------------------------------------------------------ */

static bool pn532_sam_configuration(void)
{
    /* SAMConfiguration: normal mode, timeout 0, use IRQ = 0 */
    uint8_t cmd[] = {PN532_CMD_SAMCONFIGURATION, 0x01, 0x00, 0x00};
    if (!pn532_send_command(cmd, sizeof(cmd))) return false;

    uint8_t resp[2];
    int len = pn532_read_response(resp, sizeof(resp));
    /* Response is CMD+1 = 0x15 */
    return (len >= 1 && resp[0] == 0x15);
}

/* RFConfiguration item 0x05 (MaxRetries): limit passive-activation retries
 * so InListPassiveTarget answers "no card" quickly instead of searching
 * forever. Keeping the PN532 idle between polls means an ESP32 reset is far
 * less likely to land mid-transfer and leave the bus stuck. */
static bool pn532_set_max_retries(uint8_t passive_retries)
{
    uint8_t cmd[] = {PN532_CMD_RFCONFIGURATION, 0x05,
                     0xFF,              /* MxRtyATR (default) */
                     0x01,              /* MxRtyPSL (default) */
                     passive_retries};  /* MxRtyPassiveActivation */
    if (!pn532_send_command(cmd, sizeof(cmd))) return false;
    uint8_t resp[2];
    int len = pn532_read_response(resp, sizeof(resp));
    return (len >= 1 && resp[0] == PN532_CMD_RFCONFIGURATION + 1);
}

static int pn532_read_passive_target(uint8_t *uid, uint8_t *uid_len)
{
    /* InListPassiveTarget: MaxTg=1, BrTy=0 (106 kbps ISO14443A) */
    uint8_t cmd[] = {PN532_CMD_INLISTPASSIVETARGET, 0x01, 0x00};
    if (!pn532_send_command(cmd, sizeof(cmd))) return -1;

    uint8_t resp[32];
    int len = pn532_read_response(resp, sizeof(resp));
    /* resp[0] = 0x4B (CMD+1), resp[1] = NbTg */
    if (len < 2 || resp[0] != 0x4B || resp[1] == 0) {
        return -1;  /* No card */
    }

    /* resp[2] = Tg, resp[3] = SENS_RES[0], resp[4] = SENS_RES[1],
     * resp[5] = SEL_RES, resp[6] = NFCIDLength, resp[7..] = NFCID */
    if (len < 7) return -1;
    uint8_t nfcid_len = resp[6];
    if (nfcid_len > MAX_UID_LEN || len < 7 + nfcid_len) return -1;

    memcpy(uid, &resp[7], nfcid_len);
    *uid_len = nfcid_len;
    return 0;
}

/* ------------------------------------------------------------------ */
/*  I2C bus init                                                       */
/* ------------------------------------------------------------------ */

/* Read SDA/SCL with the pins as pulled-up inputs. */
static void i2c_read_lines(int *sda, int *scl)
{
    gpio_config_t io = {
        .pin_bit_mask = (1ULL << CONFIG_DOOR_PN532_SDA_PIN) |
                        (1ULL << CONFIG_DOOR_PN532_SCL_PIN),
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
    };
    gpio_config(&io);
    esp_rom_delay_us(50);
    *sda = gpio_get_level(CONFIG_DOOR_PN532_SDA_PIN);
    *scl = gpio_get_level(CONFIG_DOOR_PN532_SCL_PIN);
}

/* Standard I2C bus recovery (I2C spec UM10204 §3.1.16).
 *
 * If the ESP32 resets in the middle of a PN532 transfer, the PN532 (which
 * stays powered) can be left driving SDA low, waiting for clocks that never
 * come. Clocking SCL up to 9 times lets it finish the byte and release SDA;
 * a STOP condition then returns the bus to idle. If SCL itself is held low
 * we cannot clock, so we just report it. */
static void i2c_bus_recover(void)
{
    int sda, scl;
    i2c_read_lines(&sda, &scl);
    ESP_LOGI(TAG, "Idle lines: SDA(GPIO%d)=%d SCL(GPIO%d)=%d (expect 1/1)",
             CONFIG_DOOR_PN532_SDA_PIN, sda, CONFIG_DOOR_PN532_SCL_PIN, scl);
    /* Recovery runs on every boot, even with both lines high: if the ESP32
     * was reset while the PN532 was sending a '1' bit, SDA reads high but the
     * PN532 is still mid-byte, and would misread our next START. */

    /* SCL may be clock-stretched for a while after a reset: wait up to 100 ms */
    for (int i = 0; i < 100 && !scl; i++) {
        vTaskDelay(pdMS_TO_TICKS(1));
        scl = gpio_get_level(CONFIG_DOOR_PN532_SCL_PIN);
    }
    if (!scl) {
        ESP_LOGE(TAG, "Bus recovery: SCL held low by the PN532 - power-cycle it "
                      "(or wire its reset pin) to clear");
        return;
    }

    /* Drive SCL as open-drain and clock until SDA is released */
    gpio_config_t scl_od = {
        .pin_bit_mask = 1ULL << CONFIG_DOOR_PN532_SCL_PIN,
        .mode         = GPIO_MODE_INPUT_OUTPUT_OD,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
    };
    gpio_config(&scl_od);
    gpio_set_level(CONFIG_DOOR_PN532_SCL_PIN, 1);
    int pulses = 0;
    /* Always 9 clocks with SDA released: finishes any byte the PN532 was
     * sending (plus the ACK slot, which we leave as NACK so it stops). */
    for (; pulses < 9; pulses++) {
        gpio_set_level(CONFIG_DOOR_PN532_SCL_PIN, 0);
        esp_rom_delay_us(10);
        gpio_set_level(CONFIG_DOOR_PN532_SCL_PIN, 1);
        esp_rom_delay_us(10);
    }

    /* STOP: SDA low -> high while SCL is high */
    gpio_config_t sda_od = {
        .pin_bit_mask = 1ULL << CONFIG_DOOR_PN532_SDA_PIN,
        .mode         = GPIO_MODE_INPUT_OUTPUT_OD,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
    };
    gpio_config(&sda_od);
    gpio_set_level(CONFIG_DOOR_PN532_SCL_PIN, 0);
    esp_rom_delay_us(10);
    gpio_set_level(CONFIG_DOOR_PN532_SDA_PIN, 0);
    esp_rom_delay_us(10);
    gpio_set_level(CONFIG_DOOR_PN532_SCL_PIN, 1);
    esp_rom_delay_us(10);
    gpio_set_level(CONFIG_DOOR_PN532_SDA_PIN, 1);
    esp_rom_delay_us(10);

    i2c_read_lines(&sda, &scl);
    ESP_LOGI(TAG, "Bus recovery: %d clock pulse(s) + STOP -> SDA=%d SCL=%d",
             pulses, sda, scl);
}

/* Probe every 7-bit address and log which ones ACK. */
static void i2c_scan(void)
{
    int found = 0;
    for (uint8_t addr = 0x08; addr < 0x78; addr++) {
        esp_err_t err = i2c_begin(addr, false);
        if (err == ESP_OK) {
            i2c_stop();
            ESP_LOGI(TAG, "I2C scan: device ACK at 0x%02X", addr);
            found++;
        } else if (addr == PN532_I2C_ADDR) {
            ESP_LOGW(TAG, "I2C scan: 0x%02X -> %s", addr, esp_err_to_name(err));
        }
    }
    ESP_LOGI(TAG, "I2C scan done: %d device(s)", found);
}

/* Pull a line low, release it, and time how long it takes to read high.
 * Reports pull-up strength: ~1-3 us with external 4.7k pull-ups, roughly
 * 5-15 us with the internal pull-ups alone. */
static void i2c_log_rise_time(int pin, const char *name)
{
    gpio_set_level(pin, 0);
    esp_rom_delay_us(20);
    int64_t t0 = esp_timer_get_time();
    gpio_set_level(pin, 1);
    while (!gpio_get_level(pin) && esp_timer_get_time() - t0 < 1000) { }
    ESP_LOGI(TAG, "%s rise time: ~%lld us", name, (long long)(esp_timer_get_time() - t0));
}

/* Hardware-reset the PN532 by pulsing its reset pin low (open-drain, so an
 * unconnected pin is harmless). After an ESP32-only reset the PN532 can be
 * left mid-command holding SCL low; only a reset or power cycle clears it. */
static void pn532_hw_reset(void)
{
#if CONFIG_DOOR_PN532_RST_PIN >= 0
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << CONFIG_DOOR_PN532_RST_PIN,
        .mode         = GPIO_MODE_INPUT_OUTPUT_OD,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
    };
    gpio_config(&io);
    int before = gpio_get_level(CONFIG_DOOR_PN532_RST_PIN);
    gpio_set_level(CONFIG_DOOR_PN532_RST_PIN, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(CONFIG_DOOR_PN532_RST_PIN, 1);
    vTaskDelay(pdMS_TO_TICKS(50));          /* PN532 start-up time */
    ESP_LOGI(TAG, "Reset pulse on GPIO%d (pin read %d before pulse)",
             CONFIG_DOOR_PN532_RST_PIN, before);
#endif
}

static void i2c_init(void)
{
    pn532_hw_reset();
    i2c_bus_recover();

    /* Both lines open-drain with pull-ups (external 4.7k recommended) */
    gpio_config_t io = {
        .pin_bit_mask = (1ULL << PIN_SDA) | (1ULL << PIN_SCL),
        .mode         = GPIO_MODE_INPUT_OUTPUT_OD,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&io));
    gpio_set_level(PIN_SDA, 1);
    gpio_set_level(PIN_SCL, 1);

    ESP_LOGI(TAG, "I2C init (bit-banged ~20 kHz, SDA=%d SCL=%d addr=0x%02X)",
             PIN_SDA, PIN_SCL, PN532_I2C_ADDR);
    if (gpio_get_level(PIN_SDA) && gpio_get_level(PIN_SCL)) {
        /* Toggling SDA alone while SCL is high would be a START/STOP; that is
         * harmless here (bus idle), and SCL is measured with SDA high. */
        i2c_log_rise_time(PIN_SCL, "SCL");
        i2c_log_rise_time(PIN_SDA, "SDA");
        i2c_stop();
    }

    i2c_scan();
}

/* ------------------------------------------------------------------ */
/*  Task                                                               */
/* ------------------------------------------------------------------ */

void nfc_task(void *arg)
{
    (void)arg;
    i2c_init();
    vTaskDelay(pdMS_TO_TICKS(100));

    /* Wake and configure PN532 */
    pn532_wakeup();
    vTaskDelay(pdMS_TO_TICKS(100));

    int retries = 0;
    while (!pn532_sam_configuration()) {
        ESP_LOGW(TAG, "SAMConfiguration failed, retrying…");
        pn532_wakeup();
        vTaskDelay(pdMS_TO_TICKS(500));
        if (++retries > 10) {
            ESP_LOGE(TAG, "Cannot initialise PN532 — task will keep trying");
            retries = 0;
        }
    }
    ESP_LOGI(TAG, "PN532 configured (normal mode)");
    if (!pn532_set_max_retries(0x10)) {
        ESP_LOGW(TAG, "RFConfiguration(MaxRetries) failed - polling stays unbounded");
    }

    uint8_t last_uid[MAX_UID_LEN] = {0};
    uint8_t last_uid_len = 0;
    int64_t last_read_time = 0;

    for (;;) {
        uint8_t uid[MAX_UID_LEN];
        uint8_t uid_len = 0;

        if (pn532_read_passive_target(uid, &uid_len) == 0) {
            int64_t now_ms = esp_timer_get_time() / 1000;

            /* Debounce: skip if same UID within DEBOUNCE_MS */
            bool same = (uid_len == last_uid_len &&
                         memcmp(uid, last_uid, uid_len) == 0 &&
                         (now_ms - last_read_time) < DEBOUNCE_MS);

            if (!same) {
                char uid_hex[2 * MAX_UID_LEN + 1] = {0};
                for (int i = 0; i < uid_len; i++) {
                    snprintf(&uid_hex[2 * i], 3, "%02X", uid[i]);
                }
                ESP_LOGI(TAG, "Card detected, UID=%s (len=%d)", uid_hex, uid_len);

                credential_data_t cred = {0};
                memcpy(cred.uid, uid, uid_len);
                cred.uid_len   = uid_len;
                cred.timestamp = (uint32_t)(esp_timer_get_time() / 1000000);

                xQueueSend(credential_queue, &cred, pdMS_TO_TICKS(100));

                memcpy(last_uid, uid, uid_len);
                last_uid_len   = uid_len;
                last_read_time = now_ms;
            }
        }

        vTaskDelay(pdMS_TO_TICKS(200));
    }
}
