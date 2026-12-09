# demo_tampered.ps1 - Demonstrate MCUboot rejecting a tampered (badly signed) image.
#
# Prerequisite: the normal firmware is flashed to the primary slot, and
# build\mcuboot-app.bin holds a signed image (scripts\build_app.ps1).
#
# What it does:
#   1. Copies the signed image and flips one byte inside the signed code area.
#   2. Checks with imgtool that the original verifies and the copy does NOT.
#   3. Flashes the tampered copy to the secondary slot WITHOUT resetting.
#   4. Resets the board itself and prints MCUboot's decision for two boots:
#        boot 1 -> secondary slot rejected as invalid (and erased),
#                  primary keeps running
#        boot 2 -> "Swap type: none": the bad image is gone, not retried
#
# Usage (close any serial monitor first):
#   $env:ESPPORT = "COM3"
#   powershell -ExecutionPolicy Bypass -File scripts\demo_tampered.ps1
# Load the IDF 4.3 env (export + venv python + Git unix tools) if not already loaded
if (-Not $env:IDF_PATH) { . (Join-Path $PSScriptRoot "idf_env.ps1") }
$ErrorActionPreference = "Stop"

if (-Not $env:ESPPORT) { Write-Host "ERROR: set `$env:ESPPORT (e.g. COM3) first" -ForegroundColor Red; exit 1 }

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$ProjectRoot = Split-Path -Parent $ScriptDir
$LabDir = Join-Path $ProjectRoot "Lab-Project-FreeRTOS-MCUBoot"
$AppDir = Join-Path $LabDir "proj\espressif\esp32\app"
$KeyPath = Join-Path $LabDir "proj\espressif\esp32\bootloader\mcuboot-private-key.pem"
$Imgtool = Join-Path $LabDir "lib\mcuboot\scripts\imgtool.py"
$Esptool = Join-Path $env:IDF_PATH "components\esptool_py\esptool\esptool.py"
$SignedBin = Join-Path $AppDir "build\mcuboot-app.bin"
$TamperedBin = Join-Path $AppDir "build\mcuboot-app-tampered.bin"
$SecondaryAddr = "0x120000"
$TamperOffset = 1024   # past the 32-byte header: inside the hashed/signed payload
$LogDir = Join-Path $ProjectRoot "demo-logs\tampered"

if (-Not (Test-Path $SignedBin)) {
    Write-Host "ERROR: No signed image at $SignedBin. Run scripts\build_app.ps1 first." -ForegroundColor Red
    exit 1
}

Write-Host "=== Creating tampered image ===" -ForegroundColor Cyan
$bytes = [System.IO.File]::ReadAllBytes($SignedBin)
$old = $bytes[$TamperOffset]
$bytes[$TamperOffset] = $old -bxor 0xFF
[System.IO.File]::WriteAllBytes($TamperedBin, $bytes)
Write-Host ("Flipped byte at offset {0}: 0x{1:X2} -> 0x{2:X2}" -f $TamperOffset, $old, $bytes[$TamperOffset])

Write-Host ""
Write-Host "=== Checking signatures with imgtool ===" -ForegroundColor Cyan
# imgtool writes to stderr on failure; keep PowerShell from treating that as fatal
$ErrorActionPreference = "Continue"
Write-Host "Original image:"
python $Imgtool verify -k $KeyPath $SignedBin 2>&1 | % { "  $_" }
$origOk = ($LASTEXITCODE -eq 0)
Write-Host "Tampered image:"
python $Imgtool verify -k $KeyPath $TamperedBin 2>&1 | % { "  $_" }
$tamperedOk = ($LASTEXITCODE -eq 0)
$ErrorActionPreference = "Stop"
if (-Not $origOk) { Write-Host "ERROR: the original image does not verify - rebuild it first." -ForegroundColor Red; exit 1 }
if ($tamperedOk) { Write-Host "ERROR: the tampered image still verifies - tampering had no effect." -ForegroundColor Red; exit 1 }
Write-Host "OK: original verifies, tampered copy fails verification." -ForegroundColor Green

Write-Host ""
Write-Host "=== Flashing tampered image to secondary slot (no reset) ===" -ForegroundColor Cyan
# --after no_reset: the board waits, so the capture below sees the first boot from the start
python $Esptool -p $env:ESPPORT -b 921600 `
    --before default_reset --after no_reset --chip esp32 `
    write_flash --flash_mode dio --flash_size detect --flash_freq 40m `
    $SecondaryAddr $TamperedBin
if ($LASTEXITCODE -ne 0) { Write-Host "ERROR: flashing failed (exit $LASTEXITCODE)" -ForegroundColor Red; exit 1 }

Write-Host ""
Write-Host "=== Resetting the board and capturing two boots ===" -ForegroundColor Cyan
python (Join-Path $ScriptDir "demo_capture.py") --port $env:ESPPORT --log-dir $LogDir `
    --boot "tampered image offered:15" `
    --boot "next boot:12"
if ($LASTEXITCODE -ne 0) { Write-Host "ERROR: serial capture failed - is a serial monitor open?" -ForegroundColor Red; exit 1 }

Write-Host ""
Write-Host "Expected: boot 1 reports the secondary slot image as not valid and boots the" -ForegroundColor Green
Write-Host "primary image unchanged; boot 2 'Swap type: none' - the tampered image was erased." -ForegroundColor Green
Write-Host "Full logs: $LogDir"
Write-Host "Note: without the PN532 reset wire, card reads need a USB power cycle after this demo." -ForegroundColor Yellow
