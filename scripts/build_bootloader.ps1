# build_bootloader.ps1 - Build MCUboot bootloader with ECDSA-P256 signing.
#
# Usage (from an ESP-IDF terminal):
#   $env:ESPPORT = "COM3"
#   powershell -ExecutionPolicy Bypass -File scripts\build_bootloader.ps1
# Load the IDF 4.3 env (export + venv python + Git unix tools) if not already loaded
if (-Not $env:IDF_PATH) { . (Join-Path $PSScriptRoot "idf_env.ps1") }
$ErrorActionPreference = "Stop"

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$ProjectRoot = Split-Path -Parent $ScriptDir
$BootDir = Join-Path $ProjectRoot "Lab-Project-FreeRTOS-MCUBoot\proj\espressif\esp32\bootloader"

if (-Not $env:IDF_PATH) {
    Write-Host "ERROR: IDF_PATH not set. Run export.bat from ESP-IDF first." -ForegroundColor Red
    exit 1
}

Push-Location $BootDir

Write-Host "=== Building MCUboot bootloader (ECDSA-P256) ===" -ForegroundColor Cyan
cmake -GNinja -DSIGNING_SCHEME=ecdsa-p256 -B build
if ($LASTEXITCODE -ne 0) { Write-Host "ERROR: cmake step failed (exit $LASTEXITCODE)" -ForegroundColor Red; Pop-Location; exit 1 }
cmake --build build
if ($LASTEXITCODE -ne 0) { Write-Host "ERROR: cmake step failed (exit $LASTEXITCODE)" -ForegroundColor Red; Pop-Location; exit 1 }

Write-Host ""
Write-Host "=== Flashing bootloader ===" -ForegroundColor Cyan
cmake --build build --target mcuboot-flash
if ($LASTEXITCODE -ne 0) { Write-Host "ERROR: cmake step failed (exit $LASTEXITCODE)" -ForegroundColor Red; Pop-Location; exit 1 }

Write-Host ""
Write-Host "Bootloader flashed. Private key at:" -ForegroundColor Green
Write-Host "  $BootDir\mcuboot-private-key.pem"
Write-Host ""
Write-Host "Keep this key - you need it to sign every firmware image."

Pop-Location
