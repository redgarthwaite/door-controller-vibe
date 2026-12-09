#!/usr/bin/env bash
# demo_tampered.sh — Demonstrate MCUboot rejecting a tampered (badly signed) image.
#
# Prerequisite: the normal firmware is flashed to the primary slot, and
# build/mcuboot-app.bin holds a signed image (scripts/build_app.sh).
#
# What it does:
#   1. Copies the signed image and flips one byte inside the signed code area.
#   2. Checks with imgtool that the original verifies and the copy does NOT.
#   3. Flashes the tampered copy to the secondary slot WITHOUT resetting.
#   4. Resets the board itself and prints MCUboot's decision for two boots:
#        boot 1 → secondary slot rejected as invalid (and erased),
#                 primary keeps running
#        boot 2 → "Swap type: none": the bad image is gone, not retried
#
# Usage (close any serial monitor first):
#   export ESPPORT=/dev/ttyUSB0
#   ./scripts/demo_tampered.sh
set -euo pipefail

: "${ESPPORT:?set ESPPORT (e.g. /dev/ttyUSB0) first}"

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_ROOT="$(dirname "$SCRIPT_DIR")"
LAB_DIR="$PROJECT_ROOT/Lab-Project-FreeRTOS-MCUBoot"
APP_DIR="$LAB_DIR/proj/espressif/esp32/app"
KEY_PATH="$LAB_DIR/proj/espressif/esp32/bootloader/mcuboot-private-key.pem"
IMGTOOL="$LAB_DIR/lib/mcuboot/scripts/imgtool.py"
ESPTOOL="$IDF_PATH/components/esptool_py/esptool/esptool.py"
SECONDARY_ADDR="0x120000"
TAMPER_OFFSET=1024   # past the 32-byte header: inside the hashed/signed payload
LOG_DIR="$PROJECT_ROOT/demo-logs/tampered"

SIGNED_BIN="$APP_DIR/build/mcuboot-app.bin"
TAMPERED_BIN="$APP_DIR/build/mcuboot-app-tampered.bin"

if [ ! -f "$SIGNED_BIN" ]; then
    echo "ERROR: No signed image at $SIGNED_BIN. Run scripts/build_app.sh first."
    exit 1
fi

echo "=== Creating tampered image ==="
cp "$SIGNED_BIN" "$TAMPERED_BIN"
python - "$TAMPERED_BIN" "$TAMPER_OFFSET" <<'EOF'
import sys
path, off = sys.argv[1], int(sys.argv[2])
with open(path, "r+b") as f:
    f.seek(off); old = f.read(1)[0]
    f.seek(off); f.write(bytes([old ^ 0xFF]))
print("Flipped byte at offset %d: 0x%02X -> 0x%02X" % (off, old, old ^ 0xFF))
EOF

echo ""
echo "=== Checking signatures with imgtool ==="
echo "Original image:"
python "$IMGTOOL" verify -k "$KEY_PATH" "$SIGNED_BIN" || {
    echo "ERROR: the original image does not verify - rebuild it first."; exit 1; }
echo "Tampered image:"
if python "$IMGTOOL" verify -k "$KEY_PATH" "$TAMPERED_BIN"; then
    echo "ERROR: the tampered image still verifies - tampering had no effect."; exit 1
fi
echo "OK: original verifies, tampered copy fails verification."

echo ""
echo "=== Flashing tampered image to secondary slot (no reset) ==="
# --after no_reset: the board waits, so the capture below sees the first boot from the start
python "$ESPTOOL" -p "$ESPPORT" -b 921600 \
    --before default_reset --after no_reset --chip esp32 \
    write_flash --flash_mode dio --flash_size detect --flash_freq 40m \
    "$SECONDARY_ADDR" "$TAMPERED_BIN"

echo ""
echo "=== Resetting the board and capturing two boots ==="
python "$SCRIPT_DIR/demo_capture.py" --port "$ESPPORT" --log-dir "$LOG_DIR" \
    --boot "tampered image offered:15" \
    --boot "next boot:12"

echo ""
echo "Expected: boot 1 reports the secondary slot image as not valid and boots the"
echo "primary image unchanged; boot 2 'Swap type: none' - the tampered image was erased."
echo "Full logs: $LOG_DIR"
echo "Note: without the PN532 reset wire, card reads need a power cycle after this demo."
