# setup.ps1 - Clone the Lab-Project-FreeRTOS-MCUBoot framework and prepare the build env.
#
# Run once from the project root:
#   powershell -ExecutionPolicy Bypass -File scripts\setup.ps1
$ErrorActionPreference = "Stop"

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$ProjectRoot = Split-Path -Parent $ScriptDir
$LabDir = Join-Path $ProjectRoot "Lab-Project-FreeRTOS-MCUBoot"

Write-Host "=== Door Controller - Environment Setup ===" -ForegroundColor Cyan

# 1. Clone the lab project (if not already present)
if (-Not (Test-Path $LabDir)) {
    Write-Host "[1/5] Cloning Lab-Project-FreeRTOS-MCUBoot..."
    git clone https://github.com/FreeRTOS/Lab-Project-FreeRTOS-MCUBoot.git $LabDir
} else {
    Write-Host "[1/5] Lab project already present."
}

# 2. Init submodules (mcuboot, then esp-idf inside it)
Write-Host "[2/5] Initialising submodules..."
Push-Location $LabDir
git submodule update --init lib/mcuboot
Push-Location "lib\mcuboot"
git submodule update --init ext/mbedtls
git submodule update --init boot/espressif/hal/esp-idf
# ESP-IDF's own submodules (esptool, mbedtls, lwip, ...) are needed to build
Push-Location "boot\espressif\hal\esp-idf"
# Only components/* (examples/* contain paths too long for Windows git)
$idfSubs = git config -f .gitmodules --get-regexp '\.path$' | ForEach-Object { ($_ -split ' ')[1] } | Where-Object { $_ -like 'components/*' }
git -c core.longpaths=true submodule update --init --recursive --depth 1 -- $idfSubs
Pop-Location
Pop-Location

# 3. Apply patches
Write-Host "[3/5] Applying patches..."
$mcubootDir = Join-Path $LabDir "lib\mcuboot"
$mcubootPatch = Join-Path $LabDir "patches\mcuboot.patch"
$idfDir = Join-Path $mcubootDir "boot\espressif\hal\esp-idf"
$idfPatch = Join-Path $LabDir "patches\esp-idf.patch"

Push-Location $mcubootDir
$check = git apply --check $mcubootPatch 2>&1
if ($LASTEXITCODE -eq 0) {
    git apply $mcubootPatch
    Write-Host "       mcuboot patch applied."
} else {
    Write-Host "       mcuboot patch already applied or conflicts - skipping."
}
Pop-Location

Push-Location $idfDir
$check = git apply --check $idfPatch 2>&1
if ($LASTEXITCODE -eq 0) {
    git apply $idfPatch
    Write-Host "       esp-idf patch applied."
} else {
    Write-Host "       esp-idf patch already applied or conflicts - skipping."
}
Pop-Location

# 3b. Windows fixes:
#   - .py files are not executable on Windows (they open in the editor and hang
#     the build), so invoke imgtool/esptool through python explicitly.
#   - CP210x USB-UART bridges are unreliable at 2 Mbaud; flash at 921600.
#   - gdbgui (GUI debugger only) pins gevent 1.5, which does not build on
#     Python >= 3.10; skip it. setuptools >= 70 removed pkg_resources, which
#     IDF 4.3 tooling imports.
$bootCMake = Join-Path $LabDir "proj\espressif\esp32\bootloader\CMakeLists.txt"
$c = Get-Content $bootCMake -Raw
$c = $c -replace 'set\( IMGTOOL \$\{MCUBOOT_DIR\}', 'set( IMGTOOL python ${MCUBOOT_DIR}'
$c = $c -replace 'set\( ESPTOOL \$\{IDF_PATH\}', 'set( ESPTOOL python ${IDF_PATH}'
$c = $c -replace '-b 2000000', '-b 921600'
# "date" is a cmd.exe built-in (it prompts to set the clock), so use cmake's touch
$c = $c -replace 'COMMAND date \+%s > (\$\{BUILD_DIR\}/[a-z-]+\.txt)', 'COMMAND ${CMAKE_COMMAND} -E touch $1'
[IO.File]::WriteAllText($bootCMake, $c)
$req = Join-Path $idfDir "requirements.txt"
(Get-Content $req) -replace '^(gdbgui==|pygdbmi<=|python-socketio<)', '# (disabled: GUI debugger only, not buildable on py3.11) $1' |
    Set-Content $req -Encoding ascii

# 4. Install ESP-IDF tools
Write-Host "[4/5] Installing ESP-IDF tools..."
$installScript = Join-Path $idfDir "install.bat"
if (Test-Path $installScript) {
    & cmd /c $installScript
    $envPy = Get-ChildItem "$env:USERPROFILE\.espressif\python_env\idf4.3_*\Scripts\python.exe" | Select-Object -First 1
    if ($envPy) {
        & $envPy.FullName -m pip install "setuptools<70"
        & $envPy.FullName -m pip install -r (Join-Path $mcubootDir "scripts\requirements.txt")
    }
} else {
    Write-Host "       install.bat not found - run ESP-IDF installer manually."
    Write-Host "       See: https://docs.espressif.com/projects/esp-idf/en/v4.3.5/esp32/get-started/windows-setup.html"
}

# 5. Copy our firmware into the lab project tree
Write-Host "[5/5] Linking firmware into the lab project tree..."
$AppDest = Join-Path $LabDir "proj\espressif\esp32\app"
$FirmwareSrc = Join-Path $ProjectRoot "firmware"

if (Test-Path $AppDest) {
    $BackupDest = "${AppDest}.orig"
    if (-Not (Test-Path $BackupDest)) {
        Rename-Item $AppDest $BackupDest
        Write-Host "       Backed up original app -> app.orig"
    }
}

# On Windows we use a directory junction instead of a symlink (no admin required)
if (-Not (Test-Path $AppDest)) {
    cmd /c mklink /J $AppDest $FirmwareSrc
    Write-Host "       Created junction: $AppDest -> $FirmwareSrc"
}

# Copy bootloader.conf
$BootConfSrc = Join-Path $FirmwareSrc "bootloader.conf"
$BootConfDest = Join-Path $LabDir "proj\espressif\esp32\bootloader\bootloader.conf"
Copy-Item $BootConfSrc $BootConfDest -Force

Pop-Location

Write-Host ""
Write-Host "=== Setup complete ===" -ForegroundColor Green
Write-Host ""
Write-Host "Before every build session, open an ESP-IDF terminal:"
Write-Host "  . $idfDir\export.ps1"
Write-Host '  $env:PATH = "C:\Program Files\Git\usr\bin;$env:PATH"   # printf/date used by the build'
Write-Host ""
Write-Host "Or use the ESP-IDF Command Prompt shortcut if you installed the ESP-IDF Tools Installer."
Write-Host ""
Write-Host "Then follow the README to build the bootloader and app."
