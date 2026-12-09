#!/usr/bin/env bash
# flash_app.sh — Flash the signed firmware directly to the primary slot.
#
# Usage:
#   export ESPPORT=/dev/ttyUSB0
#   ./scripts/flash_app.sh
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_ROOT="$(dirname "$SCRIPT_DIR")"
APP_DIR="$PROJECT_ROOT/Lab-Project-FreeRTOS-MCUBoot/proj/espressif/esp32/app"

cd "$APP_DIR"

echo "=== Flashing to primary slot (0x20000) ==="
cmake --build build --target mcuboot-app-flash
echo "Done. Reset the board to boot the new image."
