@echo off
setlocal
cd /d "%~dp0"
set "SINGLE_TERMINAL=1"

set "WEB_DIR=%~dp0Web administracion"
set "LLAMA_DIR=%~dp0llam.cpp"
set "INFO_DIR=%~dp0Info"

if not exist "%WEB_DIR%\start-server.bat" (
    echo No se encontro el lanzador de Web administracion.
    exit /b 1
)
if not exist "%LLAMA_DIR%\build_and_run.bat" (
    echo No se encontro el lanzador de llam.cpp.
    exit /b 1
)
if not exist "%INFO_DIR%\run.bat" (
    echo No se encontro el lanzador de Info.
    exit /b 1
)

echo Iniciando Web administracion en http://127.0.0.1:3000...
pushd "%WEB_DIR%"
call start-server.bat
popd

echo Iniciando Info en http://127.0.0.1:10000...
pushd "%INFO_DIR%"
call run.bat
popd

echo Iniciando llam.cpp en http://127.0.0.1:8081...
echo En su ventana se solicitara elegir el modelo GGUF.
call "%LLAMA_DIR%\build_and_run.bat"

echo.
echo Los tres lanzadores se han abierto en ventanas independientes.
echo Web administracion: http://127.0.0.1:3000
echo llam.cpp:           http://127.0.0.1:8081
echo Info:               http://127.0.0.1:10000
exit /b 0