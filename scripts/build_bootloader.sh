#!/usr/bin/env bash
# build_bootloader.sh — Build MCUboot bootloader with ECDSA-P256 signing.
#
# Usage:
#   export ESPPORT=/dev/ttyUSB0   # or COM3 on Windows
#   ./scripts/build_bootloader.sh
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_ROOT="$(dirname "$SCRIPT_DIR")"
BOOT_DIR="$PROJECT_ROOT/Lab-Project-FreeRTOS-MCUBoot/proj/espressif/esp32/bootloader"

if [ -z "${IDF_PATH:-}" ]; then
    echo "ERROR: IDF_PATH not set. Run:"
    echo "  source $PROJECT_ROOT/Lab-Project-FreeRTOS-MCUBoot/lib/mcuboot/boot/espressif/hal/esp-idf/export.sh"
    exit 1
fi

cd "$BOOT_DIR"

echo "=== Building MCUboot bootloader (ECDSA-P256) ==="
cmake -GNinja -DSIGNING_SCHEME=ecdsa-p256 -B build
cmake --build build

echo ""
echo "=== Flashing bootloader ==="
cmake --build build --target mcuboot-flash

echo ""
echo "Bootloader flashed. Private key at:"
echo "  $BOOT_DIR/mcuboot-private-key.pem"
echo ""
echo "Keep this key — you'll need it to sign every firmware image."
