@echo off
setlocal EnableExtensions
title AMP LOG COLLECTOR - save Guest-Serial.log to Desktop

echo.
echo  AMP LOG COLLECTOR
echo  Copies the current VM log to your Desktop so you can send
echo  it for analysis. This does NOT change or delete anything.
echo.

set "ROOT="
if exist "%~dp0Data\Android" set "ROOT=%~dp0"
if not defined ROOT if exist "C:\AfterMotionZ - PC\AlightMotionPortable-v0.3\AlightMotionPortable\Data\Android" set "ROOT=C:\AfterMotionZ - PC\AlightMotionPortable-v0.3\AlightMotionPortable\"
if not defined ROOT for /d %%D in ("C:\AfterMotionZ*") do if exist "%%~fD\AlightMotionPortable\Data\Android" set "ROOT=%%~fD\AlightMotionPortable\"
if not defined ROOT for /d %%D in ("C:\AfterMotionZ*") do if exist "%%~fD\Data\Android" set "ROOT=%%~fD\"

if not defined ROOT echo [X] Data folder not found. Put this file next to AlightMotionPortable.exe and run it again.
if not defined ROOT pause
if not defined ROOT exit /b 1

echo  Install folder: %ROOT%
echo.

set "LOGF=%ROOT%Logs\Guest-Serial.log"
if not exist "%LOGF%" echo [X] Log not found: %LOGF%
if not exist "%LOGF%" echo     Press START VM once, wait 3 minutes, then run this file again.
if not exist "%LOGF%" pause
if not exist "%LOGF%" exit /b 2

for %%F in ("%LOGF%") do echo  Log found - %%~zF bytes - %%~tF
echo.

set "DESK=%USERPROFILE%\Desktop"
if not exist "%DESK%" set "DESK=%USERPROFILE%\OneDrive\Desktop"
if not exist "%DESK%" set "DESK=%PUBLIC%\Desktop"
if not exist "%DESK%" set "DESK=%ROOT%Logs"

set "STAMP=%TIME%"
set "STAMP=%STAMP::=-%"
set "STAMP=%STAMP:.=-%"
set "STAMP=%STAMP: =_%"
set "STAMP=%STAMP:,=-%"
set "DEST=%DESK%\Guest-Serial_%STAMP%.log"
copy /Y "%LOGF%" "%DEST%" >nul 2>&1
if exist "%DEST%" set "COPYOK=1"

if not defined COPYOK set "DEST=%DESK%\Guest-Serial-amp.log"
if not defined COPYOK copy /Y "%LOGF%" "%DEST%" >nul 2>&1
if exist "%DEST%" set "COPYOK=1"

echo  ---------------- QUICK CHECK ----------------
echo  Success marker AMP-AMWATCH - count:
find /C /I "AMP-AMWATCH" "%LOGF%"
echo  Success marker installed ABI OK - count:
find /C /I "installed ABI OK" "%LOGF%"
echo  Disk corruption EXT4-fs error - count must be 0:
find /C /I "EXT4-fs error" "%LOGF%"
echo  Clean reinstall marker APK seed copied - count:
find /C /I "APK seed copied" "%LOGF%"
echo  ---------------------------------------------
echo.
if defined COPYOK echo  DONE - a copy of the log is saved here:
if defined COPYOK echo      %DEST%
if defined COPYOK echo  Send that file to the assistant.
if not defined COPYOK echo [X] Copy failed - send the original file: %LOGF%
echo.
pause
exit /b 0
