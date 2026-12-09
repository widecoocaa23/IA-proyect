@echo off
setlocal
cd /d "%~dp0"

set "GPP=C:\msys64\mingw64\bin\g++.exe"
set "MSYS2_BIN=C:\msys64\mingw64\bin"
set "EXE=%~dp0InfoPC.exe"
set "DLL_DIR=%~dp0dll"

if not exist "%GPP%" (
    echo No se encontro GCC en la ruta esperada.
    echo Instala MSYS2 y luego ejecuta: pacman -S --noconfirm mingw-w64-x86_64-gcc
    pause
    exit /b 1
)

taskkill /F /IM InfoPC.exe >nul 2>&1

set "PATH=%MSYS2_BIN%;%PATH%"
"%GPP%" -std=c++17 -O2 "%~dp0info.cpp" -o "%EXE%" -lws2_32
if errorlevel 1 (
    echo Error al compilar info.cpp.
    pause
    exit /b 1
)

if not exist "%DLL_DIR%" mkdir "%DLL_DIR%"
for %%D in ("%~dp0*.dll") do move /Y "%%~fD" "%DLL_DIR%" >nul 2>&1
copy /Y "C:\msys64\mingw64\bin\libgcc_s_seh-1.dll" "%DLL_DIR%" >nul 2>&1
copy /Y "C:\msys64\mingw64\bin\libisl-23.dll" "%DLL_DIR%" >nul 2>&1
copy /Y "C:\msys64\mingw64\bin\libgmp-10.dll" "%DLL_DIR%" >nul 2>&1
copy /Y "C:\msys64\mingw64\bin\libmpc-3.dll" "%DLL_DIR%" >nul 2>&1
copy /Y "C:\msys64\mingw64\bin\libmpfr-6.dll" "%DLL_DIR%" >nul 2>&1
copy /Y "C:\msys64\mingw64\bin\libwinpthread-1.dll" "%DLL_DIR%" >nul 2>&1
copy /Y "C:\msys64\mingw64\bin\libstdc++-6.dll" "%DLL_DIR%" >nul 2>&1
copy /Y "C:\msys64\mingw64\bin\libzstd.dll" "%DLL_DIR%" >nul 2>&1
copy /Y "C:\msys64\mingw64\bin\zlib1.dll" "%DLL_DIR%" >nul 2>&1

echo Compilacion correcta.
echo Iniciando servidor en http://127.0.0.1:10000
start "" http://127.0.0.1:10000
set "PATH=%DLL_DIR%;%PATH%"
if /I "%SINGLE_TERMINAL%"=="1" (
    start "" /b "%EXE%"
) else (
    start "" "%EXE%"
)
