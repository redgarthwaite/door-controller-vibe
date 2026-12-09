# flash_app.ps1 - Flash the signed firmware directly to the primary slot.
#
# Usage (from an ESP-IDF terminal):
#   $env:ESPPORT = "COM3"
#   powershell -ExecutionPolicy Bypass -File scripts\flash_app.ps1
# Load the IDF 4.3 env (export + venv python + Git unix tools) if not already loaded
if (-Not $env:IDF_PATH) { . (Join-Path $PSScriptRoot "idf_env.ps1") }
$ErrorActionPreference = "Stop"

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$ProjectRoot = Split-Path -Parent $ScriptDir
$AppDir = Join-Path $ProjectRoot "Lab-Project-FreeRTOS-MCUBoot\proj\espressif\esp32\app"

Push-Location $AppDir

Write-Host "=== Flashing to primary slot (0x20000) ===" -ForegroundColor Cyan
cmake --build build --target mcuboot-app-flash
if ($LASTEXITCODE -ne 0) { Write-Host "ERROR: cmake step failed (exit $LASTEXITCODE)" -ForegroundColor Red; Pop-Location; exit 1 }

# Partition table (NVS for Wi-Fi) lives after the MCUboot scratch area
$PartBin = Join-Path $AppDir "build\partition_table\partition-table.bin"
Write-Host "=== Flashing partition table (0x260000) ===" -ForegroundColor Cyan
python "$env:IDF_PATH\components\esptool_py\esptool\esptool.py" -p $env:ESPPORT -b 921600 --chip esp32 `
    --before default_reset --after hard_reset write_flash 0x260000 $PartBin
if ($LASTEXITCODE -ne 0) { Write-Host "ERROR: partition table flash failed" -ForegroundColor Red; Pop-Location; exit 1 }
Write-Host "Done. Reset the board to boot the new image." -ForegroundColor Green

Pop-Location
