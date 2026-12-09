# start.ps1 — Start Mosquitto (TLS) and the Node.js host server
# Usage: .\host\start.ps1
# Press Ctrl+C to stop both.

$ErrorActionPreference = "Stop"
$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path

# Find Mosquitto
$mosquitto = Get-Command mosquitto -ErrorAction SilentlyContinue
if (-not $mosquitto) {
    $defaultPath = "C:\Program Files\mosquitto\mosquitto.exe"
    if (Test-Path $defaultPath) {
        $mosquitto = $defaultPath
    } else {
        Write-Host "ERROR: mosquitto not found in PATH or at $defaultPath" -ForegroundColor Red
        exit 1
    }
} else {
    $mosquitto = $mosquitto.Source
}

$confPath = Join-Path $ScriptDir "mosquitto.conf"
if (-not (Test-Path $confPath)) {
    Write-Host "ERROR: mosquitto.conf not found at $confPath" -ForegroundColor Red
    exit 1
}

# Install npm dependencies if needed
$nodeModules = Join-Path $ScriptDir "node_modules"
if (-not (Test-Path $nodeModules)) {
    Write-Host "Installing npm dependencies..."
    Push-Location $ScriptDir
    npm install
    Pop-Location
}

Write-Host "Starting Mosquitto (TLS on port 8883)..." -ForegroundColor Cyan
$mqProc = Start-Process -FilePath $mosquitto -ArgumentList "-c", $confPath, "-v" `
    -PassThru -NoNewWindow

Write-Host "Starting Node.js host server (HTTPS on port 3000)..." -ForegroundColor Cyan
$nodeProc = Start-Process -FilePath "node" -ArgumentList (Join-Path $ScriptDir "server.js") `
    -PassThru -NoNewWindow

Write-Host ""
Write-Host "Both services running. Press Ctrl+C to stop." -ForegroundColor Green
Write-Host "  Dashboard: https://localhost:3000/"
Write-Host "  Mosquitto: mqtts://localhost:8883"
Write-Host ""

try {
    # Wait for either process to exit
    while (-not $mqProc.HasExited -and -not $nodeProc.HasExited) {
        Start-Sleep -Milliseconds 500
    }
} finally {
    # Clean up both processes on exit
    if (-not $mqProc.HasExited) {
        Write-Host "Stopping Mosquitto..." -ForegroundColor Yellow
        Stop-Process -Id $mqProc.Id -Force -ErrorAction SilentlyContinue
    }
    if (-not $nodeProc.HasExited) {
        Write-Host "Stopping Node.js server..." -ForegroundColor Yellow
        Stop-Process -Id $nodeProc.Id -Force -ErrorAction SilentlyContinue
    }
    Write-Host "Done." -ForegroundColor Cyan
}
