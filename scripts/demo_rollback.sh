#!/usr/bin/env bash
# demo_rollback.sh — Demonstrate MCUboot rollback of an unconfirmed image.
#
# Prerequisite: the normal (confirmed) firmware is flashed to the primary slot.
#
# What it does:
#   1. Builds v2.0.0 with boot_set_confirmed() disabled, signs it, and flashes
#      it to the secondary slot WITHOUT resetting the board.
#   2. Restores main.c (always, via trap) and rebuilds the normal confirmed
#      image, so build/ never holds the unconfirmed test image.
#   3. Resets the board itself and prints MCUboot's decision for three boots:
#        boot 1 → test swap, runs v2.0.0 (unconfirmed)
#        boot 2 → "Swap type: revert", back to the base version
#        boot 3 → "Swap type: none", base version stays
#
# Usage (close any serial monitor first):
#   export ESPPORT=/dev/ttyUSB0
#   ./scripts/demo_rollback.sh [base-version, default 1.0.0]
set -euo pipefail

BASE_VERSION="${1:-1.0.0}"
: "${ESPPORT:?set ESPPORT (e.g. /dev/ttyUSB0) first}"

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_ROOT="$(dirname "$SCRIPT_DIR")"
LAB_DIR="$PROJECT_ROOT/Lab-Project-FreeRTOS-MCUBoot"
APP_DIR="$LAB_DIR/proj/espressif/esp32/app"
MAIN_C="$PROJECT_ROOT/firmware/main/main.c"
KEY_PATH="$LAB_DIR/proj/espressif/esp32/bootloader/mcuboot-private-key.pem"
LOG_DIR="$PROJECT_ROOT/demo-logs/rollback"

# Always restore main.c and rebuild the confirmed image, even if a step fails
restore() {
    if [ -f "$MAIN_C.bak" ]; then
        mv "$MAIN_C.bak" "$MAIN_C"
        echo ""
        echo "=== Rebuilding normal (confirmed) v$BASE_VERSION so build/ is safe to flash ==="
        if ! "$SCRIPT_DIR/build_app.sh" "$BASE_VERSION" > /dev/null; then
            echo "WARNING: rebuild of v$BASE_VERSION failed - build/ may still hold the UNCONFIRMED"
            echo "         test image. Run scripts/build_app.sh $BASE_VERSION before flash_app.sh."
        fi
    fi
}
trap restore EXIT

echo "=== Building UNCONFIRMED image (for rollback demo) ==="
cp "$MAIN_C" "$MAIN_C.bak"
sed -i 's|boot_set_confirmed();|// boot_set_confirmed(); /* DISABLED FOR ROLLBACK DEMO */|' "$MAIN_C"

cd "$APP_DIR"
cmake \
    -DSIGNING_SCHEME=ecdsa-p256 \
    -DKEY_PATH="$KEY_PATH" \
    -DAPP_VERSION=2.0.0 \
    -GNinja \
    -B build
cmake --build build
cmake --build build --target mcuboot-app

echo ""
echo "=== Flashing unconfirmed v2.0.0 to secondary slot (no reset) ==="
# --after no_reset: the board waits, so the capture below sees the first boot from the start
python "$IDF_PATH/components/esptool_py/esptool/esptool.py" -p "$ESPPORT" -b 921600 \
    --before default_reset --after no_reset --chip esp32 \
    write_flash --flash_mode dio --flash_size detect --flash_freq 40m \
    0x120000 build/mcuboot-app.bin

restore
trap - EXIT

echo ""
echo "=== Resetting the board and capturing three boots ==="
python "$SCRIPT_DIR/demo_capture.py" --port "$ESPPORT" --log-dir "$LOG_DIR" \
    --boot "test boot of v2.0.0:30" \
    --boot "rollback:30" \
    --boot "stays on v$BASE_VERSION:12"

echo ""
echo "Expected: boot 1 'Firmware version: 2.0.0'; boot 2 'Swap type: revert' then"
echo "'Firmware version: $BASE_VERSION'; boot 3 'Swap type: none', image_ok=0x1."
echo "Full logs: $LOG_DIR"
echo "Note: without the PN532 reset wire, card reads need a power cycle after this demo."
