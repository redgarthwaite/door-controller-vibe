#!/usr/bin/env bash
# build_app.sh — Build and sign the door controller firmware image.
#
# Usage:
#   export ESPPORT=/dev/ttyUSB0
#   ./scripts/build_app.sh [version]
#
# Examples:
#   ./scripts/build_app.sh 1.0.0        # Build v1.0.0
#   ./scripts/build_app.sh 2.0.0        # Build v2.0.0 for upgrade
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_ROOT="$(dirname "$SCRIPT_DIR")"
LAB_DIR="$PROJECT_ROOT/Lab-Project-FreeRTOS-MCUBoot"
APP_DIR="$LAB_DIR/proj/espressif/esp32/app"
KEY_PATH="$LAB_DIR/proj/espressif/esp32/bootloader/mcuboot-private-key.pem"

VERSION="${1:-1.0.0}"

if [ -z "${IDF_PATH:-}" ]; then
    echo "ERROR: IDF_PATH not set. Run:"
    echo "  source $LAB_DIR/lib/mcuboot/boot/espressif/hal/esp-idf/export.sh"
    exit 1
fi

if [ ! -f "$KEY_PATH" ]; then
    echo "ERROR: Signing key not found at $KEY_PATH"
    echo "Build the bootloader first: ./scripts/build_bootloader.sh"
    exit 1
fi

cd "$APP_DIR"

echo "=== Building Door Controller firmware v${VERSION} ==="
cmake \
    -DSIGNING_SCHEME=ecdsa-p256 \
    -DKEY_PATH="$KEY_PATH" \
    -DAPP_VERSION="$VERSION" \
    -GNinja \
    -B build

cmake --build build

echo ""
echo "=== Signing image ==="
cmake --build build --target mcuboot-app

echo ""
echo "Signed image: $APP_DIR/build/mcuboot-app.bin"
echo "Version:      $VERSION"
