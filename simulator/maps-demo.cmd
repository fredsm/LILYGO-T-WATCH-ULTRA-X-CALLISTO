@echo off
cd /d "%~dp0"
twatch_desktop.exe --maps-demo --sd-root "%~dp0sim-sd"
if errorlevel 1 pause
