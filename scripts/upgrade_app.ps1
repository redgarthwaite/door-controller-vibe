# upgrade_app.ps1 - Flash the signed firmware to the SECONDARY slot.
# MCUboot will swap it in on the next boot.
#
# Usage (from an ESP-IDF terminal):
#   $env:ESPPORT = "COM3"
#   powershell -ExecutionPolicy Bypass -File scripts\upgrade_app.ps1
# Load the IDF 4.3 env (export + venv python + Git unix tools) if not already loaded
if (-Not $env:IDF_PATH) { . (Join-Path $PSScriptRoot "idf_env.ps1") }
$ErrorActionPreference = "Stop"

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$ProjectRoot = Split-Path -Parent $ScriptDir
$AppDir = Join-Path $ProjectRoot "Lab-Project-FreeRTOS-MCUBoot\proj\espressif\esp32\app"

Push-Location $AppDir

Write-Host "=== Flashing to secondary slot (0x120000) - upgrade path ===" -ForegroundColor Cyan
cmake --build build --target mcuboot-app-upgrade
if ($LASTEXITCODE -ne 0) { Write-Host "ERROR: cmake step failed (exit $LASTEXITCODE)" -ForegroundColor Red; Pop-Location; exit 1 }

Write-Host ""
Write-Host "Done. Reset the board. MCUboot will swap the new image into the primary slot." -ForegroundColor Green
Write-Host ""
Write-Host "IMPORTANT: If the new image does NOT call boot_set_confirmed()," -ForegroundColor Yellow
Write-Host "the NEXT reboot will roll back to the previous image." -ForegroundColor Yellow

Pop-Location
