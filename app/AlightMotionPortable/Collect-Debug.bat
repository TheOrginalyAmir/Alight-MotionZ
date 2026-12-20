@echo off
rem Alight Motion Portable - collect debug package (double-click helper)
setlocal
set SCRIPT_DIR=%~dp0
powershell -NoProfile -ExecutionPolicy Bypass -File "%SCRIPT_DIR%Scripts\0-Collect-Debug.ps1"
echo.
pause
