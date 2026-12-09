#!/usr/bin/env bash
# setup.sh — Clone the Lab-Project-FreeRTOS-MCUBoot framework and prepare the build env.
#
# Run once from the project root:
#   chmod +x scripts/setup.sh && ./scripts/setup.sh
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_ROOT="$(dirname "$SCRIPT_DIR")"
LAB_DIR="$PROJECT_ROOT/Lab-Project-FreeRTOS-MCUBoot"

echo "=== Door Controller — Environment Setup ==="

# 1. Clone the lab project (if not already present)
if [ ! -d "$LAB_DIR" ]; then
    echo "[1/5] Cloning Lab-Project-FreeRTOS-MCUBoot…"
    git clone https://github.com/FreeRTOS/Lab-Project-FreeRTOS-MCUBoot.git "$LAB_DIR"
else
    echo "[1/5] Lab project already present."
fi

# 2. Init submodules (mcuboot, then esp-idf inside it)
echo "[2/5] Initialising submodules…"
cd "$LAB_DIR"
git submodule update --init lib/mcuboot
cd lib/mcuboot
git submodule update --init ext/mbedtls
git submodule update --init boot/espressif/hal/esp-idf

# 3. Apply patches
echo "[3/5] Applying patches…"
cd "$LAB_DIR"
if ! git -C lib/mcuboot apply --check ../../patches/mcuboot.patch 2>/dev/null; then
    echo "       mcuboot patch already applied or conflicts — skipping."
else
    git -C lib/mcuboot apply ../../patches/mcuboot.patch
fi

IDF_DIR="$LAB_DIR/lib/mcuboot/boot/espressif/hal/esp-idf"
if ! git -C "$IDF_DIR" apply --check "$LAB_DIR/patches/esp-idf.patch" 2>/dev/null; then
    echo "       esp-idf patch already applied or conflicts — skipping."
else
    git -C "$IDF_DIR" apply "$LAB_DIR/patches/esp-idf.patch"
fi

# 4. Install ESP-IDF tools
echo "[4/5] Installing ESP-IDF tools…"
"$IDF_DIR/install.sh"

# 5. Copy our firmware into the lab project tree
echo "[5/5] Linking firmware into the lab project tree…"
DEST="$LAB_DIR/proj/espressif/esp32/app"
if [ -d "$DEST" ]; then
    echo "       Backing up original app → app.orig"
    mv "$DEST" "${DEST}.orig" 2>/dev/null || true
fi
# Symlink our firmware directory
ln -sf "$PROJECT_ROOT/firmware" "$DEST"
# Copy bootloader.conf
cp "$PROJECT_ROOT/firmware/bootloader.conf" \
   "$LAB_DIR/proj/espressif/esp32/bootloader/bootloader.conf"

echo ""
echo "=== Setup complete ==="
echo ""
echo "Before every build session, source the IDF environment:"
echo "  source $IDF_DIR/export.sh"
echo ""
echo "Then follow the README to build the bootloader and app."
