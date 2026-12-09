@echo off
taskkill /IM homelab-manager.exe /F >nul 2>&1
taskkill /IM homelab-server.exe /F >nul 2>&1
if not exist build\bin mkdir build\bin
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\Tools\VsDevCmd.bat" -arch=x64
if errorlevel 1 exit /b %errorlevel%
cl /std:c++17 /EHsc /Ithird_party /Fo:build\ src\server.cpp third_party\sqlite3.c /Fe:build\bin\homelab-server.exe Ws2_32.lib
if errorlevel 1 exit /b %errorlevel%
cl /std:c++17 /EHsc /Fo:build\manager.obj src\manager.cpp /Fe:build\bin\homelab-manager.exe