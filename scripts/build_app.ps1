# build_app.ps1 - Build and sign the door controller firmware image.
#
# Usage (from an ESP-IDF terminal):
#   $env:ESPPORT = "COM3"
#   powershell -ExecutionPolicy Bypass -File scripts\build_app.ps1 1.0.0
#   powershell -ExecutionPolicy Bypass -File scripts\build_app.ps1 2.0.0
# Load the IDF 4.3 env (export + venv python + Git unix tools) if not already loaded
if (-Not $env:IDF_PATH) { . (Join-Path $PSScriptRoot "idf_env.ps1") }
$ErrorActionPreference = "Stop"

$Version = if ($args[0]) { $args[0] } else { "1.0.0" }

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$ProjectRoot = Split-Path -Parent $ScriptDir
$LabDir = Join-Path $ProjectRoot "Lab-Project-FreeRTOS-MCUBoot"
$AppDir = Join-Path $LabDir "proj\espressif\esp32\app"
$KeyPath = Join-Path $LabDir "proj\espressif\esp32\bootloader\mcuboot-private-key.pem"

if (-Not $env:IDF_PATH) {
    Write-Host "ERROR: IDF_PATH not set. Run export.bat from ESP-IDF first." -ForegroundColor Red
    exit 1
}

if (-Not (Test-Path $KeyPath)) {
    Write-Host "ERROR: Signing key not found at $KeyPath" -ForegroundColor Red
    Write-Host "Build the bootloader first: scripts\build_bootloader.ps1"
    exit 1
}

Push-Location $AppDir

Write-Host "=== Building Door Controller firmware v$Version ===" -ForegroundColor Cyan
cmake `
    -DSIGNING_SCHEME=ecdsa-p256 `
    -DKEY_PATH="$KeyPath" `
    -DAPP_VERSION="$Version" `
    -GNinja `
    -B build
if ($LASTEXITCODE -ne 0) { Write-Host "ERROR: cmake step failed (exit $LASTEXITCODE)" -ForegroundColor Red; Pop-Location; exit 1 }

cmake --build build
if ($LASTEXITCODE -ne 0) { Write-Host "ERROR: cmake step failed (exit $LASTEXITCODE)" -ForegroundColor Red; Pop-Location; exit 1 }

Write-Host ""
Write-Host "=== Signing image ===" -ForegroundColor Cyan
cmake --build build --target mcuboot-app
if ($LASTEXITCODE -ne 0) { Write-Host "ERROR: cmake step failed (exit $LASTEXITCODE)" -ForegroundColor Red; Pop-Location; exit 1 }

Write-Host ""
Write-Host "Signed image: $AppDir\build\mcuboot-app.bin" -ForegroundColor Green
Write-Host "Version:      $Version"

Pop-Location
