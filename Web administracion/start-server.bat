@echo off
cd /d "%~dp0"
if /I "%SINGLE_TERMINAL%"=="1" (
	start "Homelab Manager" /b build\bin\homelab-manager.exe
) else (
	start "Homelab Manager" cmd /k build\bin\homelab-manager.exe
)