# Door Controller Project — CLAUDE.md

## Project Overview
ESP32 door controller with MCUboot, FreeRTOS, presence sensing (LD2410C), NFC credential reading (PN532), and a Node.js host server with live dashboard.

## Architecture
- **Firmware**: ESP-IDF v4.3 + FreeRTOS, built as MCUboot-compatible images using the Lab-Project-FreeRTOS-MCUBoot framework
- **Host**: Node.js (Express + ws + mqtt) serving a real-time dashboard
- **Communication**: WebSocket (presence stream, device→server) + MQTT (credentials, commands, state)

## Key Decisions
- Using Lab-Project-FreeRTOS-MCUBoot (not raw MCUboot Espressif port) because it provides the FreeRTOS integration, patched ESP-IDF linker scripts, and build targets for MCUboot image signing/flashing
- ESP-IDF v4.3 is pinned by the lab project's submodule — do NOT update
- ECDSA-P256 for image signing (industry standard, smallest key/signature size)
- PN532 over I2C (changed from SPI at the owner's request to match the hardware wiring; addr 0x24, 100 kHz)
- LD2410C on UART2 at 256000 baud (chip's default)
- All pins and network addresses configurable via `idf.py menuconfig`

## MQTT Topics
| Topic | Direction | QoS | Retained | Payload |
|-------|-----------|-----|----------|---------|
| `door/status` | device→broker | 1 | yes | `"online"` or `"offline"` (LWT) |
| `door/credential` | device→broker | 1 | no | `{"uid":"AABBCCDD","timestamp":1702000000}` |
| `door/command` | host→device | 1 | no | `{"action":"grant","unlock_time":5}` or `{"action":"deny"}` |
| `door/state` | device→broker | 1 | no | `{"state":"locked"}` or `{"state":"unlocked","remaining":N}` |

## Flash Layout
| Region | Address | Size |
|--------|---------|------|
| MCUboot bootloader | 0x1000 | 44 KB |
| Primary slot | 0x20000 | 1 MB |
| Secondary slot | 0x120000 | 1 MB |
| Scratch | 0x220000 | 256 KB |
| Partition table | 0x260000 | 4 KB (`firmware/partitions.csv`) |
| NVS (Wi-Fi) | 0x261000 | 24 KB |
| PHY init | 0x267000 | 4 KB |

## Build Commands
```bash
# One-time setup
./scripts/setup.sh
source Lab-Project-FreeRTOS-MCUBoot/lib/mcuboot/boot/espressif/hal/esp-idf/export.sh

# Build & flash bootloader (once)
export ESPPORT=/dev/ttyUSB0
./scripts/build_bootloader.sh

# Build, sign, and flash firmware
./scripts/build_app.sh 1.0.0
./scripts/flash_app.sh

# Upgrade path (secondary slot)
./scripts/build_app.sh 2.0.0
./scripts/upgrade_app.sh

# Host server
cd host && npm install && node server.js
```

## Pin Assignments (defaults, configurable via menuconfig)
- LD2410C: UART2, TX=GPIO17, RX=GPIO16
- PN532: I2C (port 0), SDA=GPIO21, SCL=GPIO22
- Door LED: GPIO2

## Working with this codebase
- Firmware lives in `firmware/` and gets symlinked into the lab project during setup
- The `sdkconfig.defaults` has all defaults; run `idf.py menuconfig` to customise
- Host server watches `allowlist.json` for access control entries
- Dashboard is a single self-contained HTML file at `host/public/index.html`
