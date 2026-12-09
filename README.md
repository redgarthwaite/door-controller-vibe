# ESP32 Door Controller

A complete door access controller built on ESP32 with MCUboot secure boot, FreeRTOS tasks, mmWave presence sensing, NFC credential reading, and a real-time web dashboard.

## System Architecture

```
┌───────────────────────────────────────────────────┐
│                     Laptop                         │
│                                                   │
│  ┌─────────────┐  ┌───────────────────────────┐   │
│  │  Mosquitto   │  │     Host Server (Node.js) │   │
│  │  MQTT Broker │  │                           │   │
│  │  :1883       │◄─┤  Express + WebSocket      │   │
│  │              │  │  MQTT client              │   │
│  │              │──►│  Access decision engine   │   │
│  └──────┬───────┘  │  Dashboard UI (:3000)     │   │
│         │          └───────────┬───────────────┘   │
│         │  MQTT                │  WebSocket /ws     │
└─────────┼──────────────────────┼───────────────────┘
          │                      │
     ─ ─ ─│─ ─ Wi-Fi ─ ─ ─ ─ ─ ─│─ ─
          │                      │
┌─────────┼──────────────────────┼───────────────────┐
│         │        ESP32         │                   │
│  ┌──────┴──────┐  ┌───────────┴───────────┐       │
│  │  MQTT Task  │  │   WebSocket Task      │       │
│  │  - pub cred │  │   - stream presence   │       │
│  │  - sub cmd  │  │     at ≥10 Hz         │       │
│  │  - pub state│  └───────────────────────┘       │
│  └──────┬──────┘                                   │
│         │          ┌──────────────┐                │
│  ┌──────┴──────┐   │  Door Task   │                │
│  │  NFC Task   │──►│  - LED on/off│                │
│  │  (PN532 I2C)│   │  - countdown │                │
│  └─────────────┘   └──────────────┘                │
│                                                    │
│  ┌─────────────┐                                   │
│  │ Presence    │                                   │
│  │ (LD2410C    │  MCUboot → FreeRTOS app           │
│  │  UART)      │                                   │
│  └─────────────┘                                   │
└────────────────────────────────────────────────────┘
```

## Hardware

| Component | Model | Interface | Default Pins |
|-----------|-------|-----------|-------------|
| MCU | ESP32 DevKitC (WROOM-32) | — | — |
| Presence sensor | HLK-LD2410C mmWave | UART2 | TX=17, RX=16 |
| NFC reader | PN532 | I2C (port 0, addr 0x24) | SDA=21, SCL=22 (set PN532 switches to I2C: SEL0=ON, SEL1=OFF) |
| Door strike | Onboard LED | GPIO | GPIO2 |

All pins are configurable via `idf.py menuconfig` under "Door Controller Configuration".

## Prerequisites

- **Windows 10/11** with PowerShell 5.1+
- **Git**, **Python 3.8+**, **pip**, **CMake ≥ 3.5**, **Ninja**
- **Node.js 16+** and **npm**
- **Mosquitto** MQTT broker (download from [mosquitto.org](https://mosquitto.org/download/))
- Two NFC cards/fobs (13.56 MHz ISO14443A) for testing grant and deny

## Quick Start

### 1. Clone and set up

```powershell
git clone <this-repo> door-controller
cd door-controller

# Set up the MCUboot + ESP-IDF build environment
.\scripts\setup.ps1

# Source ESP-IDF (do this in every new terminal)
. .\Lab-Project-FreeRTOS-MCUBoot\lib\mcuboot\boot\espressif\hal\esp-idf\export.ps1
```

### 2. Configure Wi-Fi and addresses

```powershell
cd Lab-Project-FreeRTOS-MCUBoot\proj\espressif\esp32\app
idf.py menuconfig
# Navigate: Door Controller Configuration → Wi-Fi Settings
#   Set your SSID and password
# Navigate: Door Controller Configuration → MQTT Settings
#   Set broker URI to mqtt://<your-laptop-ip>:1883
# Navigate: Door Controller Configuration → WebSocket Settings
#   Set URI to ws://<your-laptop-ip>:3000/ws
# Save and exit
```

### 3. Build and flash the bootloader (once)

```powershell
$env:ESPPORT = "COM3"   # Adjust for your system
.\scripts\build_bootloader.ps1
# This builds MCUboot with ECDSA-P256 signing and flashes it
# The signing key is generated at:
#   Lab-Project-FreeRTOS-MCUBoot\proj\espressif\esp32\bootloader\mcuboot-private-key.pem
```

### 4. Build and flash firmware v1

```powershell
.\scripts\build_app.ps1 -Version 1.0.0
.\scripts\flash_app.ps1
```

### 5. Start the host server

```powershell
# In a new terminal:
# Start Mosquitto (if not running as a service)
Start-Process mosquitto -ArgumentList "-v"

# Start the host server
cd host
npm install
node server.js
# Dashboard at http://localhost:3000
```

### 6. Open the dashboard

Navigate to `http://localhost:3000` in your browser.

## Demo Steps

### 1. Power on — MCUboot boot log

Connect the ESP32 and open a serial monitor (`idf.py monitor`). You'll see MCUboot verifying and loading the signed image from the primary slot, followed by the firmware printing its version.

### 2. Presence detection

Walk toward and away from the LD2410C sensor. The dashboard shows real-time distance (cm) and a rolling 30-second chart. Response latency is under 500 ms.

### 3. Badge access

- **Allowed card**: Tap a card whose UID is in `host/allowlist.json`. The dashboard shows the read and "GRANT", the LED stays on for 5 seconds, then relocks.
- **Unknown card**: Tap a card not in the allow list. The dashboard shows "DENY" and the LED blinks 3×.
- **Manual unlock**: Click the unlock button on the dashboard.

### 4. Offline / reconnect

- Unplug the ESP32. The dashboard shows "Offline" within the MQTT keepalive window (15s default).
- Plug it back in. It reconnects to Wi-Fi, MQTT, and WebSocket automatically.

### 5. Server restart recovery

- Kill and restart the Node.js server or Mosquitto. The ESP32 firmware reconnects without rebooting.

### 6. MCUboot upgrade (v1 → v2)

```powershell
# Build v2 and flash to the secondary slot
.\scripts\build_app.ps1 -Version 2.0.0
.\scripts\upgrade_app.ps1
# Reset the board — MCUboot swaps v2 in
# The dashboard shows firmware version 2.0.0
```

### 7. MCUboot rollback

```powershell
# Close any serial monitor first. The script builds and flashes an unconfirmed
# v2.0.0 (boot_set_confirmed disabled), rebuilds the normal v1.0.0 so build\ stays
# safe to flash, then resets the board itself and prints three boots:
#   boot 1: "Swap type: test"   -> Firmware version: 2.0.0
#   boot 2: "Swap type: revert" -> Firmware version: 1.0.0
#   boot 3: "Swap type: none", image_ok=0x1 -> stays on 1.0.0
$env:ESPPORT = "COM3"
.\scripts\demo_rollback.ps1
# Full serial logs: demo-logs\rollback\
```

Without the PN532 reset wire (RSTO → ~1 kΩ → GPIO4), the reader needs a USB
power cycle after this demo, because the demo resets only the ESP32.

### 8. Tampered image rejection

The script flips one byte of the signed image, confirms with imgtool that the
original verifies and the copy does not, flashes the copy to the secondary slot,
then resets the board itself and prints two boots:
boot 1 shows `[ERR] Image in the secondary slot is not valid!` and keeps running
v1.0.0; boot 2 shows `Swap type: none` (the bad image was erased). Logs go to
`demo-logs\tampered\`.

```powershell
# Close any serial monitor first
$env:ESPPORT = "COM3"
.\scripts\demo_tampered.ps1
```

## MQTT Protocol

| Topic | Direction | QoS | Retained | Payload |
|-------|-----------|-----|----------|---------|
| `door/status` | Device → Broker | 1 | ✓ | `"online"` or `"offline"` (LWT) |
| `door/credential` | Device → Broker | 1 | ✗ | `{"uid":"AABB...","timestamp":1702000000}` |
| `door/command` | Host → Device | 1 | ✗ | `{"action":"grant","unlock_time":5}` or `{"action":"deny"}` |
| `door/state` | Device → Broker | 1 | ✗ | `{"state":"locked"}` or `{"state":"unlocked","remaining":N}` |

## WebSocket Protocol

The device streams presence data to `ws://<host>:3000/ws` at ≥10 Hz:

```json
{
  "seq": 42,
  "timestamp": 1702000000123,
  "distance_cm": 150,
  "target_state": "moving",
  "energy": 65,
  "fw_version": "1.0.0"
}
```

## Flash Layout

| Region | Start | Size | Purpose |
|--------|-------|------|---------|
| MCUboot | 0x1000 | 44 KB | Secure bootloader |
| Primary slot | 0x20000 | 1 MB | Active firmware |
| Secondary slot | 0x120000 | 1 MB | Upgrade staging |
| Scratch | 0x220000 | 256 KB | Swap workspace |

## Project Structure

```
├── CLAUDE.md              # Claude Code context & project decisions
├── README.md              # This file
├── firmware/              # ESP32 firmware (ESP-IDF + FreeRTOS)
│   ├── CMakeLists.txt     # MCUboot-compatible build, sign/flash targets
│   ├── bootloader.conf    # MCUboot flash layout
│   ├── sdkconfig.defaults
│   └── main/
│       ├── main.c         # Entry: NVS, Wi-Fi, MCUboot confirm, start tasks
│       ├── app_events.h   # Shared event bits, queue types, globals
│       ├── wifi_manager.c # Wi-Fi STA with exponential backoff reconnect
│       ├── presence_sensor.c  # LD2410C UART binary frame parser
│       ├── nfc_reader.c   # PN532 I2C driver (manual frame protocol)
│       ├── ws_client.c    # WebSocket client streaming presence JSON
│       ├── mqtt_task.c    # MQTT client with LWT, credential pub, command sub
│       └── door_lock.c    # LED control: unlock countdown, deny blink
├── host/                  # Node.js host server
│   ├── package.json
│   ├── server.js          # Express + WebSocket + MQTT bridge
│   ├── allowlist.json     # Authorised card UIDs
│   └── public/
│       └── index.html     # Self-contained dashboard (dark theme)
├── scripts/
│   ├── setup.ps1           # One-time: clone lab project, patch, install IDF
│   ├── build_bootloader.ps1
│   ├── build_app.ps1       # Build + sign a firmware version
│   ├── flash_app.ps1       # Flash to primary slot
│   ├── upgrade_app.ps1     # Flash to secondary slot (upgrade path)
│   ├── demo_rollback.ps1   # Rollback demo: unconfirmed v2.0.0, auto-captured boots
│   ├── demo_tampered.ps1   # Rejection demo: tampered image, auto-captured boots
│   └── demo_capture.py     # Resets the board and prints MCUboot's boot decisions
└── .gitignore
```

## References

- [Lab-Project-FreeRTOS-MCUBoot](https://github.com/FreeRTOS/Lab-Project-FreeRTOS-MCUBoot) — FreeRTOS + MCUboot reference for ESP32
- [MCUboot Espressif port](https://docs.mcuboot.com/readme-espressif.html)
- [ESP-IDF v4.3 documentation](https://docs.espressif.com/projects/esp-idf/en/v4.3.5/)
- [LD2410C datasheet](https://www.hlktech.net/index.php?id=988) — mmWave radar module
- [PN532 User Manual](https://www.nxp.com/docs/en/user-guide/141520.pdf) — NFC controller
- [Mosquitto MQTT broker](https://mosquitto.org/)
