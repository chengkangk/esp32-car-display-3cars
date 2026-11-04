param([string[]]$IdfArguments = @('build'))
throw 'OBD repository: legacy 1.8 V2 build is disabled; 1.75-B is not adapted. See README.md.'
$ErrorActionPreference = 'Stop'
$carProjectRoot = Split-Path $PSScriptRoot -Parent
$env:IDF_PATH = Join-Path $PSScriptRoot 'esp-idf-v5.5.5'
$env:IDF_TOOLS_PATH = 'C:\Espressif\tools'
$env:IDF_PYTHON_ENV_PATH = Join-Path $PSScriptRoot 'idf55-runtime\python_env'
$carPython = Join-Path $env:IDF_PYTHON_ENV_PATH 'Scripts\python.exe'
$env:PATH = "$env:IDF_PYTHON_ENV_PATH\Scripts;C:\Espressif\tools\tools\xtensa-esp-elf\esp-14.2.0_20260121\xtensa-esp-elf\bin;C:\Espressif\tools\cmake\4.0.3\bin;C:\Espressif\tools\ninja\1.12.1;C:\Espressif\tools\git\cmd;$env:PATH"
if (!(Test-Path "$carProjectRoot\firmware\s3-car-app\managed_components\waveshare__esp32_s3_touch_amoled_1_8\esp32_s3_touch_amoled_1_8.c")) {
    & $carPython "$env:IDF_PATH\tools\idf.py" -C "$carProjectRoot\firmware\s3-car-app" -B "$carProjectRoot\build-s3-app" reconfigure
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
& $carPython "$PSScriptRoot\configure_s3_car_apps.py"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $carPython "$PSScriptRoot\patch_s3_bsp.py"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $carPython "$PSScriptRoot\patch_s3_performance.py"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $carPython "$PSScriptRoot\patch_s3_wifi_page.py"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $carPython "$PSScriptRoot\patch_s3_desktop.py"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $carPython "$PSScriptRoot\patch_s3_status_bar.py"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $carPython "$PSScriptRoot\patch_s3_time_settings.py"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $carPython "$PSScriptRoot\patch_s3_clock.py"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $carPython "$PSScriptRoot\patch_s3_app_icons.py"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $carPython "$env:IDF_PATH\tools\idf.py" -C "$carProjectRoot\firmware\s3-car-app" -B "$carProjectRoot\build-s3-app" @IdfArguments
exit $LASTEXITCODE
