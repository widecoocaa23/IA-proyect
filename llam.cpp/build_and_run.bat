@echo off
setlocal EnableDelayedExpansion
cd /d "%~dp0"

rem ================= CONFIGURACION DE LLAMA-SERVER =================
rem Edita estos valores antes de iniciar el servidor.
set "LLAMA_CTX=131072"
set "LLAMA_FLASH_ATTN=on"
set "LLAMA_CACHE_TYPE_K=q8_0"
set "LLAMA_CACHE_TYPE_V=q8_0"
set "LLAMA_BATCH=256"
set "LLAMA_UBATCH=128"
set "LLAMA_PARALLEL=1"
set "LLAMA_FIT=on"
set "LLAMA_TEMP=0.6"
set "LLAMA_TOP_K=20"
set "LLAMA_TOP_P=0.95"
set "LLAMA_N=8192"
set "LLAMA_HOST=127.0.0.1"
set "LLAMA_PORT=8081"
rem ==================================================================

set "GPP=C:\msys64\mingw64\bin\g++.exe"
if exist "%GPP%" (
  set "PATH=C:\msys64\mingw64\bin;%PATH%"
  "%GPP%" -std=c++17 -O2 proyecto.cpp -o proyecto.exe -lwinhttp -lws2_32
) else (
  where cl.exe >nul 2>&1
  if errorlevel 1 (
    if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\Common7\Tools\VsDevCmd.bat" set "VS_ROOT=%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools"
    for /f "usebackq delims=" %%V in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS_ROOT=%%V"
    if not defined VS_ROOT (
      echo No se encontro GCC de MSYS2 ni herramientas C++ de Visual Studio.
      echo Instala MSYS2 en C:\msys64 o Visual Studio con 'Desktop development with C++'.
      pause
      exit /b 1
    )
    call "!VS_ROOT!\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64 >nul
  )

  cl /nologo /EHsc /std:c++17 proyecto.cpp /link winhttp.lib ws2_32.lib
)
if errorlevel 1 (
  echo.
  echo Error al compilar proyecto.cpp.
  pause
  exit /b 1
)

set "SERVER=%~dp0llama-b12426-bin-win-cuda-13.5-x64\llama-server.exe"
set "MODEL_DIR=%~dp0models"
set "LOG_DIR=%~dp0logs"
if not exist "%LOG_DIR%" mkdir "%LOG_DIR%"
for /f "delims=" %%I in ('powershell -NoProfile -ExecutionPolicy Bypass -Command "(Get-Date -Format 'yyyy-MM-dd_HH-mm-ss')"') do set "TS=%%I"
set "EVENTS_FILE=%LOG_DIR%\%TS%_server.sql"
> "%EVENTS_FILE%" echo CREATE TABLE IF NOT EXISTS system_info (id INTEGER PRIMARY KEY AUTOINCREMENT, timestamp TEXT NOT NULL, os_name TEXT NOT NULL, os_version TEXT NOT NULL, kernel TEXT NOT NULL, hostname TEXT NOT NULL, cpu TEXT NOT NULL, gpu TEXT NOT NULL, ram_total_mb TEXT NOT NULL, disk_total_gb TEXT NOT NULL, software TEXT NOT NULL);
>> "%EVENTS_FILE%" echo CREATE TABLE IF NOT EXISTS server_events (id INTEGER PRIMARY KEY AUTOINCREMENT, timestamp TEXT NOT NULL, event TEXT NOT NULL, status TEXT NOT NULL, detail TEXT NOT NULL, path TEXT NOT NULL, disk TEXT NOT NULL);
>> "%EVENTS_FILE%" echo CREATE TABLE IF NOT EXISTS llama_usage (id INTEGER PRIMARY KEY AUTOINCREMENT, timestamp TEXT NOT NULL, prompt_tokens INTEGER, completion_tokens INTEGER, total_tokens INTEGER, session_total_tokens INTEGER NOT NULL, request_max_tokens INTEGER NOT NULL, server_n INTEGER, gpu_available INTEGER NOT NULL, gpu_name TEXT, gpu_temperature_c INTEGER, gpu_utilization_pct INTEGER, vram_used_mib INTEGER, vram_total_mib INTEGER, vram_utilization_pct INTEGER, gpu_power_draw_w REAL, gpu_power_limit_w REAL, gpu_power_utilization_pct INTEGER, gpu_fan_speed_pct INTEGER);
powershell -NoProfile -ExecutionPolicy Bypass -Command "$os = Get-CimInstance Win32_OperatingSystem; $cpu = (Get-CimInstance Win32_Processor | Select-Object -First 1).Name; $gpu = (Get-CimInstance Win32_VideoController | Select-Object -First 1).Name; $ram = [math]::Round((Get-CimInstance Win32_ComputerSystem).TotalPhysicalMemory / 1MB, 0); $disk = (Get-CimInstance Win32_LogicalDisk -Filter \"DeviceID='C:'\" | Select-Object -First 1).Size; $diskGb = if ($disk) { [math]::Round($disk / 1024 / 1024 / 1024, 0) } else { 0 }; $software = 'Windows ' + $os.Version + ' | ' + $cpu + ' | ' + $gpu + ' | RAM=' + $ram + 'MB | DISK=' + $diskGb + 'GB'; $sql = \"INSERT INTO system_info (timestamp, os_name, os_version, kernel, hostname, cpu, gpu, ram_total_mb, disk_total_gb, software) VALUES ('{0}', '{1}', '{2}', '{3}', '{4}', '{5}', '{6}', '{7}', '{8}', '{9}');\" -f (Get-Date -Format 'yyyy-MM-ddTHH:mm:ss'), $os.Caption, $os.Version, $os.Version, $env:COMPUTERNAME, $cpu, $gpu, $ram, $diskGb, $software; Add-Content -Path '%EVENTS_FILE%' -Value $sql -Encoding UTF8"
if not exist "%SERVER%" set "SERVER=F:\MODELO IA\llama-b12426-bin-win-cuda-13.5-x64\llama-server.exe"
if not exist "%SERVER%" (
  echo No se encontro llama-server.exe.
  pause
  exit /b 1
)
if not exist "%MODEL_DIR%" mkdir "%MODEL_DIR%"

:select_model
set "MODEL="
set /a MODEL_COUNT=0
echo.
echo Modelos disponibles en "%MODEL_DIR%":
for /f "delims=" %%M in ('dir /b /a-d "%MODEL_DIR%\*.gguf" 2^>nul') do (
  set /a MODEL_COUNT+=1
  set "MODEL_!MODEL_COUNT!=%%M"
  echo   !MODEL_COUNT!^) %%M
)
if !MODEL_COUNT! EQU 0 (
  echo No hay modelos GGUF en la carpeta models.
  echo Copia uno o mas archivos .gguf dentro de:
  echo "%MODEL_DIR%"
  pause
  exit /b 1
)

echo.
set "MODEL_CHOICE=%~1"
if not defined MODEL_CHOICE set /p "MODEL_CHOICE=Escribe el numero del modelo que quieres usar (0=todos, C=cancelar): "
if not defined MODEL_CHOICE goto select_model
if /I "%MODEL_CHOICE%"=="C" (
  echo Seleccion cancelada.
  exit /b 0
)
echo(!MODEL_CHOICE!|%SystemRoot%\System32\findstr.exe /r /x "[0-9][0-9]*" >nul || goto select_model
if !MODEL_CHOICE! EQU 0 goto launch_all_models
if !MODEL_CHOICE! LSS 1 goto select_model
if !MODEL_CHOICE! GTR !MODEL_COUNT! goto select_model
for /l %%N in (1,1,!MODEL_COUNT!) do if "!MODEL_CHOICE!"=="%%N" set "MODEL=%MODEL_DIR%\!MODEL_%%N!"
if not exist "%MODEL%" goto select_model

echo Modelo seleccionado: %MODEL%

echo Abriendo el asistente de configuracion recomendado...
call :configure_model "%MODEL%"
if errorlevel 1 exit /b 1

echo Iniciando llama-server...
powershell -NoProfile -ExecutionPolicy Bypass -Command "$ts = Get-Date -Format 'yyyy-MM-ddTHH:mm:ss'; $sql = \"INSERT INTO server_events (timestamp, event, status, detail, path, disk) VALUES ('{0}', 'startup', 'ok', 'Se inicia llama-server', '{1}', '{2}');\" -f $ts, '%~dp0', '%~d0'; Add-Content -Path '%EVENTS_FILE%' -Value $sql -Encoding UTF8"
start "llama-server" /b "%SERVER%" -m "%MODEL%" -c %LLAMA_CTX% -fa %LLAMA_FLASH_ATTN% -ctk %LLAMA_CACHE_TYPE_K% -ctv %LLAMA_CACHE_TYPE_V% -b %LLAMA_BATCH% -ub %LLAMA_UBATCH% -np %LLAMA_PARALLEL% --fit %LLAMA_FIT% --temp %LLAMA_TEMP% --top-k %LLAMA_TOP_K% --top-p %LLAMA_TOP_P% -n %LLAMA_N% --host %LLAMA_HOST% --port %LLAMA_PORT%
call :wait_for_llama
if errorlevel 1 (
  echo Error: llama-server no estuvo listo en http://127.0.0.1:%LLAMA_PORT%.
  taskkill /im llama-server.exe /t /f >nul 2>&1
  pause
  exit /b 1
)

echo.
echo Compilacion correcta.
echo Ejecutando proyecto...
:run_single_project
proyecto.exe
set "PROJECT_EXIT_CODE=%errorlevel%"
if "%PROJECT_EXIT_CODE%"=="42" (
  echo Reiniciando llama-server por solicitud de /reset...
  taskkill /im llama-server.exe /t /f >nul 2>&1
  timeout /t 2 /nobreak >nul
  start "llama-server" /b "%SERVER%" -m "%MODEL%" -c %LLAMA_CTX% -fa %LLAMA_FLASH_ATTN% -ctk %LLAMA_CACHE_TYPE_K% -ctv %LLAMA_CACHE_TYPE_V% -b %LLAMA_BATCH% -ub %LLAMA_UBATCH% -np %LLAMA_PARALLEL% --fit %LLAMA_FIT% --temp %LLAMA_TEMP% --top-k %LLAMA_TOP_K% --top-p %LLAMA_TOP_P% -n %LLAMA_N% --host %LLAMA_HOST% --port %LLAMA_PORT%
  call :wait_for_llama
  if errorlevel 1 exit /b 1
  goto run_single_project
)
echo Cerrando llama-server para liberar RAM y VRAM...
powershell -NoProfile -ExecutionPolicy Bypass -Command "$ts = Get-Date -Format 'yyyy-MM-ddTHH:mm:ss'; $sql = \"INSERT INTO server_events (timestamp, event, status, detail, path, disk) VALUES ('{0}', 'shutdown', 'ok', 'Se cierra llama-server', '{1}', '{2}');\" -f $ts, '%~dp0', '%~d0'; Add-Content -Path '%EVENTS_FILE%' -Value $sql -Encoding UTF8"
taskkill /im llama-server.exe /t /f >nul 2>&1
if not "%PROJECT_EXIT_CODE%"=="0" (
  echo.
  echo Error al ejecutar proyecto.exe.
  pause
  exit /b %PROJECT_EXIT_CODE%
)

pause
exit /b 0

:wait_for_llama
echo Esperando a que llama-server termine de cargar el modelo...
for /l %%I in (1,1,90) do (
  powershell -NoProfile -ExecutionPolicy Bypass -Command "$response=try { Invoke-WebRequest -UseBasicParsing -Uri 'http://127.0.0.1:%LLAMA_PORT%/health' -TimeoutSec 1 } catch { $_.Exception.Response }; if ($response -and [int]$response.StatusCode -eq 200) { exit 0 }; exit 1" >nul 2>&1
  if not errorlevel 1 exit /b 0
  timeout /t 1 /nobreak >nul
)
exit /b 1

:configure_model
set "CONFIG_SCRIPT=%~dp0configurar_modelo.ps1"
set "CONFIG_OUTPUT=%TEMP%\llama-config-%RANDOM%-%RANDOM%.txt"
powershell -NoProfile -ExecutionPolicy Bypass -File "%CONFIG_SCRIPT%" -ModelPath "%~1" -CurrentCtx "%LLAMA_CTX%" -CurrentFlashAttention "%LLAMA_FLASH_ATTN%" -CurrentCacheTypeK "%LLAMA_CACHE_TYPE_K%" -CurrentCacheTypeV "%LLAMA_CACHE_TYPE_V%" -CurrentBatch "%LLAMA_BATCH%" -CurrentUBatch "%LLAMA_UBATCH%" -CurrentParallel "%LLAMA_PARALLEL%" -CurrentFit "%LLAMA_FIT%" -CurrentTemperature "%LLAMA_TEMP%" -CurrentTopK "%LLAMA_TOP_K%" -CurrentTopP "%LLAMA_TOP_P%" -CurrentN "%LLAMA_N%" > "%CONFIG_OUTPUT%" 2>&1
if errorlevel 1 (
  echo Error: no se pudo completar el asistente de configuracion.
  if exist "%CONFIG_OUTPUT%" type "%CONFIG_OUTPUT%"
  if exist "%CONFIG_OUTPUT%" del "%CONFIG_OUTPUT%"
  exit /b 1
)
for /f "usebackq tokens=1,* delims==" %%A in ("%CONFIG_OUTPUT%") do set "%%A=%%B"
if exist "%CONFIG_OUTPUT%" del "%CONFIG_OUTPUT%"
echo Configuracion seleccionada: %LLAMA_CONFIG_MODE% ^| max_tokens: %LLAMA_MAX_TOKENS%
exit /b 0

:launch_all_models
echo.
echo Se iniciaran todos los modelos disponibles en puertos consecutivos.
echo Esto puede consumir mucha VRAM y RAM.

if not defined CONFIG_DONE (
  echo Abriendo el asistente de configuracion recomendado...
  call :configure_model "%MODEL_DIR%"
  if errorlevel 1 exit /b 1
  set "CONFIG_DONE=1"
)

set /a SERVER_PORT=%LLAMA_PORT%
for /l %%N in (1,1,!MODEL_COUNT!) do (
  echo Iniciando !MODEL_%%N! en el puerto !SERVER_PORT!...
  powershell -NoProfile -ExecutionPolicy Bypass -Command "$ts = Get-Date -Format 'yyyy-MM-ddTHH:mm:ss'; $sql = \"INSERT INTO server_events (timestamp, event, status, detail, path, disk) VALUES ('{0}', 'startup', 'ok', 'Se inicia llama-server en el puerto !SERVER_PORT!', '{1}', '{2}');\" -f $ts, '%~dp0', '%~d0'; Add-Content -Path '%EVENTS_FILE%' -Value $sql -Encoding UTF8"
  start "llama-server-%%N" /b "%SERVER%" -m "%MODEL_DIR%\!MODEL_%%N!" -c %LLAMA_CTX% -fa %LLAMA_FLASH_ATTN% -ctk %LLAMA_CACHE_TYPE_K% -ctv %LLAMA_CACHE_TYPE_V% -b %LLAMA_BATCH% -ub %LLAMA_UBATCH% -np %LLAMA_PARALLEL% --fit %LLAMA_FIT% --temp %LLAMA_TEMP% --top-k %LLAMA_TOP_K% --top-p %LLAMA_TOP_P% -n %LLAMA_N% --host %LLAMA_HOST% --port !SERVER_PORT!
  set /a SERVER_PORT+=1
)
call :wait_for_llama
if errorlevel 1 (
  echo Error: los llama-server no estuvieron listos en el puerto inicial %LLAMA_PORT%.
  taskkill /im llama-server.exe /t /f >nul 2>&1
  pause
  exit /b 1
)

echo.
echo Modelos iniciados. El cliente usara el servidor del puerto %LLAMA_PORT%.
echo Panel GPU: http://127.0.0.1:9090
echo Ejecutando proyecto...
:run_multi_project
proyecto.exe
set "PROJECT_EXIT_CODE=%errorlevel%"
if "%PROJECT_EXIT_CODE%"=="42" (
  echo Reiniciando todos los llama-server por solicitud de /reset...
  taskkill /im llama-server.exe /t /f >nul 2>&1
  timeout /t 2 /nobreak >nul
  goto launch_all_models
)
echo Cerrando llama-server para liberar RAM y VRAM...
powershell -NoProfile -ExecutionPolicy Bypass -Command "$ts = Get-Date -Format 'yyyy-MM-ddTHH:mm:ss'; $sql = \"INSERT INTO server_events (timestamp, event, status, detail, path, disk) VALUES ('{0}', 'shutdown', 'ok', 'Se cierra llama-server', '{1}', '{2}');\" -f $ts, '%~dp0', '%~d0'; Add-Content -Path '%EVENTS_FILE%' -Value $sql -Encoding UTF8"
taskkill /im llama-server.exe /t /f >nul 2>&1
if not "%PROJECT_EXIT_CODE%"=="0" (
  echo.
  echo Error al ejecutar proyecto.exe.
  pause
  exit /b %PROJECT_EXIT_CODE%
)

pause
