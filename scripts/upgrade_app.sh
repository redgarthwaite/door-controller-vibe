#!/usr/bin/env bash
# upgrade_app.sh — Flash the signed firmware to the SECONDARY slot.
# MCUboot will swap it in on the next boot.
#
# Usage:
#   export ESPPORT=/dev/ttyUSB0
#   ./scripts/upgrade_app.sh
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_ROOT="$(dirname "$SCRIPT_DIR")"
APP_DIR="$PROJECT_ROOT/Lab-Project-FreeRTOS-MCUBoot/proj/espressif/esp32/app"

cd "$APP_DIR"

echo "=== Flashing to secondary slot (0x120000) — upgrade path ==="
cmake --build build --target mcuboot-app-upgrade
echo ""
echo "Done. Reset the board. MCUboot will swap the new image into the primary slot."
echo ""
echo "IMPORTANT: If the new image does NOT call boot_set_confirmed(),"
echo "the NEXT reboot will roll back to the previous image."
