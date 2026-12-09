# Door Controller Architecture

Dec 9, 2026 · @M

High-level architecture of the ESP32 door controller system: an MCUboot-based FreeRTOS firmware that reads NFC credentials and mmWave presence data, communicates over MQTT and WebSocket to a Node.js host, and serves a real-time browser dashboard.

## Firmware Tasks and Queues

The firmware runs five FreeRTOS tasks, two queues, and three event groups, all created in `app_main()` before any task starts.

### Tasks

| Task | Function | Stack | Priority | Role |
| --- | --- | --- | --- | --- |
| `presence` | `presence_task` | 4096 B | 5 | Reads LD2410C mmWave radar frames over UART2 (256000 baud). Parses binary target-data reports (header `F4 F3 F2 F1`, data type `0x02`) and pushes `presence_data_t` structs to `presence_queue`. Overwrites oldest entry when the queue is full to keep data fresh. |
| `nfc` | `nfc_task` | 4096 B | 5 | Drives the PN532 NFC reader over I2C (address `0x24`, 100 kHz). Polls for ISO14443A cards every 200 ms using `InListPassiveTarget`. On detection, debounces (2 s same-UID window), then pushes a `credential_data_t` to `credential_queue`. |
| `mqtt` | `mqtt_client_task` | 4096 B | 4 | Waits for Wi-Fi, then connects to the MQTT broker. Publishes `online` status (retained) and subscribes to `door/command`. Its main loop blocks on `credential_queue`, publishing each credential as JSON to `door/credential`. Incoming commands set bits on `door_event_group`. |
| `ws_client` | `ws_task` | 4096 B | 4 | Waits for Wi-Fi, then opens a WebSocket to the host server at `/ws`. Reads `presence_data_t` from `presence_queue` and streams JSON at up to 10 Hz, including distance, target state, energy, and firmware version. Auto-reconnects on disconnect. |
| `door` | `door_task` | 2048 B | 6 (highest) | Waits on `door_event_group` for `GRANT`, `DENY`, or `MANUAL` bits. On grant/manual: turns LED on for `g_unlock_time_s` seconds, publishing `unlocked` state with countdown each second. On deny: blinks LED 3 times. |

### Queues

| Queue | Type | Depth | Producer | Consumer |
| --- | --- | --- | --- | --- |
| `presence_queue` | `presence_data_t` | 5 | `presence` task | `ws_client` task |
| `credential_queue` | `credential_data_t` | 4 | `nfc` task | `mqtt` task |

`presence_data_t` carries distance (cm), target state (none/moving/stationary/both), energy (0–100), and a millisecond timestamp. `credential_data_t` carries the NFC UID (up to 10 bytes) and a seconds-since-boot timestamp.

### Event Groups

| Event Group | Bits | Purpose |
| --- | --- | --- |
| `wifi_event_group` | `WIFI_CONNECTED_BIT` (bit 0) | Set when IP is obtained. `mqtt` and `ws_client` tasks block on this before connecting. Cleared on disconnect; Wi-Fi manager retries with exponential backoff (1 s to 30 s). |
| `door_event_group` | `DOOR_EVT_GRANT` (bit 0), `DOOR_EVT_DENY` (bit 1), `DOOR_EVT_MANUAL` (bit 2) | Set by the MQTT command handler. `door` task waits on any bit, clears on read. |
| `mqtt_event_group` | `MQTT_CONNECTED_BIT` (bit 0) | Set on MQTT connect, cleared on disconnect. The `mqtt` task waits on this before publishing credentials. |

## MCUboot Partitioning and Image Swap

The firmware uses MCUboot as its bootloader, providing secure boot with ECDSA-P256 image signing and a swap-based upgrade mechanism.

### Flash Layout (4 MB Flash, ESP32 DevKitC)

| Region | Start Address | Size | Purpose |
| --- | --- | --- | --- |
| Bootloader | `0x001000` | 44 KB | MCUboot bootloader. Verifies image signatures (when built with `-DSIGNING_SCHEME=ecdsa-p256`) and decides which slot to boot. |
| Primary Slot | `0x020000` | 1 MB | The active application image. This is the slot the CPU executes from after MCUboot hands off control. |
| Secondary Slot | `0x120000` | 1 MB | Holds a candidate upgrade image. Written to via `esptool` during an OTA or manual upgrade. |
| Scratch | `0x220000` | 256 KB | Temporary storage used by MCUboot during the swap operation to move image sectors between primary and secondary slots. |
| NVS | `0x260000` | (partition) | Non-volatile storage for Wi-Fi credentials and application configuration. |

### Image Signing

Images are signed with `imgtool` as part of the CMake build. The build system supports three signing schemes: `ecdsa-p256`, `rsa-2048`, and `rsa-3072`. When `-DSIGNING_SCHEME=ecdsa-p256 -DKEY_PATH=<path>.pem` is passed, `imgtool sign` wraps the raw binary with an MCUboot image header (32-byte header, 4-byte alignment) and an ECDSA-P256 signature. The bootloader embeds the corresponding public key and verifies every image before booting it. An unsigned build still runs `imgtool sign` to add the MCUboot header (version, slot size metadata) but omits the cryptographic signature.

### Swap-on-Reboot Upgrade Process

1. **Flash the upgrade image** to the secondary slot at `0x120000` using `esptool` (the `mcuboot-app-upgrade` CMake target, or `scripts/upgrade_app.sh`).
2. **Reboot the device.** MCUboot detects a valid image in the secondary slot.
3. **MCUboot swaps the images** sector by sector, using the 256 KB scratch area as temporary holding space. The primary slot image moves to secondary, and the secondary (upgrade) image moves to primary.
4. **MCUboot boots the new image** from the primary slot. The image is in a "test" state.
5. **The application confirms itself** by calling `boot_set_confirmed()` at the top of `app_main()`. This marks the primary slot image as permanent.
6. **If confirmation does not happen** (e.g., the new image crashes before reaching `boot_set_confirmed()`), the next reboot triggers an automatic **rollback**: MCUboot swaps the images back, restoring the previous known-good firmware.

This confirm-or-rollback mechanism ensures the device always has a working firmware. The `scripts/demo_rollback.sh` script demonstrates the process by flashing a tampered image that fails verification, triggering an automatic rollback to the previous version.

## MQTT Protocol

The system uses MQTT 3.1.1 with QoS 1 for all messages. The ESP32 connects directly to a Mosquitto broker, and the Node.js host server also connects as a separate MQTT client.

### Topics

| Topic | Direction | QoS | Retained | Format | Purpose |
| --- | --- | --- | --- | --- | --- |
| `door/status` | Device → Broker | 1 | Yes | Plain text: `online` or `offline` | Device availability. Published as `online` on connect. The MQTT Last Will and Testament (LWT) automatically publishes `offline` if the device disconnects unexpectedly. |
| `door/credential` | Device → Broker | 1 | No | JSON: `{"uid":"<hex>","timestamp":<seconds>}` | Published by the `mqtt` task each time the NFC reader detects a new card. The UID is uppercase hex. The host server subscribes to this topic to make access decisions. |
| `door/command` | Host → Device | 1 | No | JSON: `{"action":"grant","unlock_time":5}` or `{"action":"deny"}` or `{"action":"manual_unlock","unlock_time":5}` | Access control commands. The host publishes `grant` or `deny` after checking the credential against the allowlist. The dashboard can also send `manual_unlock`. |
| `door/state` | Device → Broker | 1 | No | JSON: `{"state":"locked"}` or `{"state":"unlocked","remaining":<seconds>}` | Current door state. Published on connect (`locked`), on unlock (with countdown), each second during countdown, and when the door re-locks. |

### Credential-to-Command Flow

1. The `nfc` task detects a card and pushes a `credential_data_t` to `credential_queue`.
2. The `mqtt` task dequeues the credential, formats it as JSON (`{"uid":"...","timestamp":...}`), and publishes to `door/credential`.
3. The host server receives the credential on `door/credential`, looks up the UID in `allowlist.json`, and publishes either `{"action":"grant","unlock_time":5}` or `{"action":"deny"}` to `door/command`.
4. The device's MQTT event handler receives the command on `door/command`, parses the JSON, and sets the corresponding bit on `door_event_group` (`DOOR_EVT_GRANT` or `DOOR_EVT_DENY`).
5. The `door` task wakes on the event bit, unlocks (LED on + state publish) or denies (LED blink), and publishes the new state to `door/state`.

### Connection Resilience

The MQTT client uses ESP-IDF's built-in reconnect. The LWT ensures `door/status` reads `offline` even if the device loses power without a clean disconnect. The `mqtt` task blocks on `MQTT_CONNECTED_BIT` before publishing credentials, so no messages are lost during a broker reconnection.

## Host Communication

The Node.js host server (`host/server.js`) runs on port 3000 and acts as the central hub between the ESP32 device, the MQTT broker, and browser-based dashboards.

### Server Components

The server uses Express for static file serving, the `ws` library for WebSocket handling, and the `mqtt` npm package to connect to the Mosquitto broker. All three run in a single Node.js process.

### WebSocket Endpoints

| Endpoint | Client | Direction | Data |
| --- | --- | --- | --- |
| `/ws` | ESP32 device | Device → Host | Presence JSON: `{"seq", "timestamp", "distance_cm", "target_state", "energy", "fw_version"}` streamed at up to 10 Hz. |
| `/dashboard` | Browser | Bidirectional | Host → Browser: event messages (`presence`, `credential`, `door_state`, `device_status`, `fw_version`, `allowlist`). Browser → Host: commands (`manual_unlock`, `add_uid`, `remove_uid`, `get_allowlist`). |

Both WebSocket servers share the same HTTP server using path-based routing on the `upgrade` event.

### Data Flow

**Presence data:** The ESP32's `ws_client` task streams presence readings to `/ws`. The host server parses each JSON message, extracts the firmware version, and broadcasts it to all connected dashboard clients as a `{"type":"presence","data":{...}}` message.

**NFC credentials (via MQTT):** The host subscribes to `door/credential`. When a credential arrives, the host checks the UID against `allowlist.json` and publishes a `grant` or `deny` command to `door/command`. It also broadcasts a `credential` event to dashboards showing the UID, timestamp, and decision.

**Door state (via MQTT):** The host subscribes to `door/state` and forwards lock/unlock state changes to dashboards as `door_state` events. It also subscribes to `door/status` for device online/offline tracking.

**Dashboard commands:** Browser clients can send `manual_unlock` (the host publishes a `grant` command to MQTT), or manage the allowlist (`add_uid`, `remove_uid`). Allowlist changes are persisted to `allowlist.json` and broadcast to all connected dashboards.

### Browser Dashboard

The dashboard (`host/public/index.html`) is a single-page app that connects to `/dashboard` via WebSocket. It displays device status (online/offline), door state with an unlock countdown, a real-time presence distance chart (canvas-based, 30-second rolling window), the last NFC credential read with its access decision, and an editable allowlist table. The dashboard reconnects automatically with exponential backoff (1 s to 10 s) on disconnect.

## TLS Protocol (Stretch Goal)

The `TLS-stretch-goal` branch adds TLS encryption to all three communication channels: MQTT (device → broker), WebSocket (device → host), and HTTPS (browser → host). The implementation uses a self-signed CA with server-only authentication.

### Certificate Infrastructure

A `scripts/gen_certs.sh` (and `.ps1`) script generates a private CA and server certificate using OpenSSL:

1. **CA certificate** (`certs/ca.crt` + `certs/ca.key`): A self-signed RSA-2048 root CA with CN `DoorControllerCA`, valid for 1 year.
2. **Server certificate** (`certs/server.crt` + `certs/server.key`): Signed by the CA, with CN `door-controller-host` and Subject Alternative Names for `localhost`, `127.0.0.1`, and the host machine's LAN IP (configurable, defaults to `192.168.1.100`).

The CA certificate is distributed to three places: embedded in the ESP32 firmware binary, loaded by the Node.js host server, and loaded by the Mosquitto broker.

### Firmware Changes

The CA certificate is embedded into the firmware binary at build time using ESP-IDF's `EMBED_TXTFILES` in `CMakeLists.txt`, which makes it available as `_binary_ca_crt_start` / `_binary_ca_crt_end` symbols.

**MQTT client** (`mqtt_task.c`): The broker URI changes from `mqtt://` to `mqtts://` (port 8883). The `esp_mqtt_client_config_t` gains `.cert_pem` pointing to the embedded CA certificate, enabling the ESP32's mbedTLS stack to verify the broker's server certificate. Common name checking is skipped (`.skip_cert_common_name_check = true`) since the device connects by IP address and the SAN covers it.

**WebSocket client** (`ws_client.c`): The URI changes from `ws://` to `wss://` (still port 3000). The `esp_websocket_client_config_t` gains the same `.cert_pem` and `.skip_cert_common_name_check` fields.

**Stack sizes**: Both `mqtt` and `ws_client` task stack sizes increase from 4096 to 8192 bytes to accommodate the mbedTLS handshake buffers.

**SDK config** (`sdkconfig.defaults`): Enables `CONFIG_ESP_TLS_USING_MBEDTLS`, sets `CONFIG_MBEDTLS_SSL_MAX_CONTENT_LEN=16384`, disables the default certificate bundle (`CONFIG_MBEDTLS_CERTIFICATE_BUNDLE=n` since only the project CA is needed), and enables `CONFIG_MQTT_TRANSPORT_SSL` and `CONFIG_WS_TRANSPORT_SSL`.

### Host Changes

**Node.js server** (`host/server.js`): Switches from `http.createServer()` to `https.createServer()` with the server key, server certificate, and CA certificate loaded from `certs/`. The server now serves the dashboard over HTTPS and accepts device WebSocket connections over WSS, both on port 3000. The MQTT client connection changes to `mqtts://localhost:8883` with the CA certificate in its options.

**Mosquitto broker** (`host/mosquitto.conf`): A new configuration file sets up a TLS listener on port 8883 with the server certificate, server key, and CA file. TLS 1.2 is the minimum version (compatible with ESP32 mbedTLS). Client certificates are not required (`require_certificate false`), making this server-authentication only.

### Security Model

This is a server-authentication-only TLS setup: the ESP32 verifies the host's identity using the embedded CA certificate, ensuring it is talking to the legitimate server. The server does not verify the ESP32's identity via client certificates. Authentication of the device is handled at the application layer (MQTT client ID, NFC credential flow). All traffic between the ESP32 and host is encrypted in transit, protecting credentials, commands, and presence data from eavesdropping on the local network.
