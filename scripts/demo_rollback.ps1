# demo_rollback.ps1 - Demonstrate MCUboot rollback of an unconfirmed image.
#
# Prerequisite: the normal (confirmed) firmware is flashed to the primary slot.
#
# What it does:
#   1. Builds v2.0.0 with boot_set_confirmed() disabled, signs it, and flashes
#      it to the secondary slot WITHOUT resetting the board.
#   2. Restores main.c and rebuilds the normal confirmed image, so build\ never
#      holds the unconfirmed test image (flash_app.ps1 would flash it otherwise).
#   3. Resets the board itself and prints MCUboot's decision for three boots:
#        boot 1 -> test swap, runs v2.0.0 (unconfirmed)
#        boot 2 -> "Swap type: revert", back to the base version
#        boot 3 -> "Swap type: none", base version stays
#
# Usage (close any serial monitor first):
#   $env:ESPPORT = "COM3"
#   powershell -ExecutionPolicy Bypass -File scripts\demo_rollback.ps1 [base-version, default 1.0.0]
# Load the IDF 4.3 env (export + venv python + Git unix tools) if not already loaded
if (-Not $env:IDF_PATH) { . (Join-Path $PSScriptRoot "idf_env.ps1") }
$ErrorActionPreference = "Stop"

$BaseVersion = if ($args[0]) { $args[0] } else { "1.0.0" }
if (-Not $env:ESPPORT) { Write-Host "ERROR: set `$env:ESPPORT (e.g. COM3) first" -ForegroundColor Red; exit 1 }

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$ProjectRoot = Split-Path -Parent $ScriptDir
$LabDir = Join-Path $ProjectRoot "Lab-Project-FreeRTOS-MCUBoot"
$AppDir = Join-Path $LabDir "proj\espressif\esp32\app"
$MainC = Join-Path $ProjectRoot "firmware\main\main.c"
$KeyPath = Join-Path $LabDir "proj\espressif\esp32\bootloader\mcuboot-private-key.pem"

Write-Host "=== Building UNCONFIRMED image (for rollback demo) ===" -ForegroundColor Cyan

# Back up and patch main.c to disable boot_set_confirmed().
# The finally block below always restores it, even if the build fails.
Copy-Item $MainC "$MainC.bak" -Force
$Utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$content = [IO.File]::ReadAllText($MainC, $Utf8NoBom)
$content = $content -replace 'boot_set_confirmed\(\);', '// boot_set_confirmed(); /* DISABLED FOR ROLLBACK DEMO */'
[IO.File]::WriteAllText($MainC, $content, $Utf8NoBom)

try {

Push-Location $AppDir
cmake `
    -DSIGNING_SCHEME=ecdsa-p256 `
    -DKEY_PATH="$KeyPath" `
    -DAPP_VERSION="2.0.0" `
    -GNinja `
    -B build
if ($LASTEXITCODE -ne 0) { Write-Host "ERROR: cmake step failed (exit $LASTEXITCODE)" -ForegroundColor Red; Pop-Location; exit 1 }

cmake --build build
if ($LASTEXITCODE -ne 0) { Write-Host "ERROR: cmake step failed (exit $LASTEXITCODE)" -ForegroundColor Red; Pop-Location; exit 1 }
cmake --build build --target mcuboot-app
if ($LASTEXITCODE -ne 0) { Write-Host "ERROR: cmake step failed (exit $LASTEXITCODE)" -ForegroundColor Red; Pop-Location; exit 1 }

Write-Host ""
Write-Host "=== Flashing unconfirmed v2.0.0 to secondary slot (no reset) ===" -ForegroundColor Cyan
# --after no_reset: the board waits, so the capture below sees the first boot from the start
python "$env:IDF_PATH\components\esptool_py\esptool\esptool.py" -p $env:ESPPORT -b 921600 `
    --before default_reset --after no_reset --chip esp32 `
    write_flash --flash_mode dio --flash_size detect --flash_freq 40m `
    0x120000 build\mcuboot-app.bin
if ($LASTEXITCODE -ne 0) { Write-Host "ERROR: flashing failed (exit $LASTEXITCODE)" -ForegroundColor Red; Pop-Location; exit 1 }
Pop-Location
} finally {
    # Restore original main.c, then rebuild the normal confirmed image so that
    # build\ does not keep the unconfirmed test image.
    Move-Item "$MainC.bak" $MainC -Force
    Write-Host ""
    Write-Host "=== Rebuilding normal (confirmed) v$BaseVersion so build\ is safe to flash ===" -ForegroundColor Cyan
    & (Join-Path $ScriptDir "build_app.ps1") $BaseVersion | Out-Null
    if ($LASTEXITCODE -ne 0) {
        Write-Host "WARNING: rebuild of v$BaseVersion failed - build\ may still hold the UNCONFIRMED" -ForegroundColor Yellow
        Write-Host "         test image. Run scripts\build_app.ps1 $BaseVersion before flash_app.ps1." -ForegroundColor Yellow
    }
}

Write-Host ""
Write-Host "=== Resetting the board and capturing three boots ===" -ForegroundColor Cyan
$LogDir = Join-Path $ProjectRoot "demo-logs\rollback"
python (Join-Path $ScriptDir "demo_capture.py") --port $env:ESPPORT --log-dir $LogDir `
    --boot "test boot of v2.0.0:30" `
    --boot "rollback:30" `
    --boot "stays on v${BaseVersion}:12"
if ($LASTEXITCODE -ne 0) { Write-Host "ERROR: serial capture failed - is a serial monitor open?" -ForegroundColor Red; exit 1 }

Write-Host ""
Write-Host "Expected: boot 1 'Firmware version: 2.0.0'; boot 2 'Swap type: revert' then" -ForegroundColor Green
Write-Host "'Firmware version: $BaseVersion'; boot 3 'Swap type: none', image_ok=0x1." -ForegroundColor Green
Write-Host "Full logs: $LogDir"
Write-Host "Note: without the PN532 reset wire, card reads need a USB power cycle after this demo." -ForegroundColor Yellow
