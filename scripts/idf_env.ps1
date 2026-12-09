# idf_env.ps1 - Load the ESP-IDF v4.3 build environment into this PowerShell.
#
# Usage (dot-source it, from the project root):
#   . .\scripts\idf_env.ps1
#
# Besides running ESP-IDF's export.ps1 it:
#   - puts the IDF 4.3 Python venv first on PATH, so the bare "python" used by
#     the CMake imgtool/esptool commands is not some other ESP-IDF's Python
#   - adds Git for Windows' Unix tools (printf, date) used by the lab project's
#     CMake custom commands
$IdfEnvRoot = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$IdfDir = Join-Path $IdfEnvRoot "Lab-Project-FreeRTOS-MCUBoot\lib\mcuboot\boot\espressif\hal\esp-idf"

# Put the IDF 4.3 venv first *before* export.ps1, so its Python-dependency
# check runs under the right interpreter (not another IDF's or the system's).
$venv = Get-ChildItem "$env:USERPROFILE\.espressif\python_env\idf4.3_*" -Directory | Select-Object -First 1
if ($venv) {
    $env:IDF_PYTHON_ENV_PATH = $venv.FullName
    $env:PATH = "$($venv.FullName)\Scripts;$env:PATH"
}

. (Join-Path $IdfDir "export.ps1") | Out-Null

if ($venv) { $env:PATH = "$($venv.FullName)\Scripts;$env:PATH" }

$gitUsrBin = "C:\Program Files\Git\usr\bin"
if (Test-Path $gitUsrBin) { $env:PATH = "$env:PATH;$gitUsrBin" }

# components/* submodules are fetched by setup.ps1; examples/* cannot be cloned
# on Windows (path length), so stop IDF's CMake from trying to re-init them all.
$env:IDF_SKIP_CHECK_SUBMODULES = "1"

Write-Host "IDF env ready: IDF_PATH=$env:IDF_PATH  python=$((Get-Command python).Source)"
