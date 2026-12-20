@echo off
setlocal EnableExtensions
title AMP FIX - reset corrupted data disk

echo.
echo  FIX for: Alight Motion stuck on the loading screen forever
echo  Cause:   corrupted data disk  Data\Android\system.qcow2
echo  Action:  rename the broken disk aside. On the next START VM a
echo           fresh disk is built and Alight Motion is reinstalled
echo           automatically by the launcher.
echo.

set "ROOT="
if exist "%~dp0Data\Android" set "ROOT=%~dp0"
if not defined ROOT if exist "C:\AfterMotionZ - PC\AlightMotionPortable-v0.3\AlightMotionPortable\Data\Android" set "ROOT=C:\AfterMotionZ - PC\AlightMotionPortable-v0.3\AlightMotionPortable\"
if not defined ROOT for /d %%D in ("C:\AfterMotionZ*") do if exist "%%~fD\AlightMotionPortable\Data\Android" set "ROOT=%%~fD\AlightMotionPortable\"
if not defined ROOT for /d %%D in ("C:\AfterMotionZ*") do if exist "%%~fD\Data\Android" set "ROOT=%%~fD\"

if not defined ROOT echo [X] Data folder not found. Put this file next to AlightMotionPortable.exe and run it again.
if not defined ROOT pause
if not defined ROOT exit /b 1

set "DATA=%ROOT%Data\Android"
set "DISK=%DATA%\system.qcow2"
echo  Install folder: %ROOT%
echo.

set "VMRUN="
tasklist /FI "IMAGENAME eq qemu-system-x86_64.exe" 2>nul | find /I "qemu-system-x86_64.exe" >nul && set "VMRUN=1"
if defined VMRUN echo [X] QEMU is still running. Press STOP in the launcher, wait until fully stopped, then run this file again.
if defined VMRUN pause
if defined VMRUN exit /b 2

set "LARUN="
tasklist /FI "IMAGENAME eq AlightMotionPortable.exe" 2>nul | find /I "AlightMotionPortable.exe" >nul && set "LARUN=1"
if defined LARUN echo [X] The launcher AlightMotionPortable.exe is still open. Close it, then run this file again.
if defined LARUN pause
if defined LARUN exit /b 3

echo  OK - VM and launcher are stopped.
echo.

if not exist "%DISK%" echo [i] system.qcow2 was not found - it was already reset before. Just press START VM in the launcher.
if not exist "%DISK%" pause
if not exist "%DISK%" exit /b 0

for %%F in ("%DISK%") do echo  Found broken disk: %%~zF bytes

set "BAK=%DISK%.CORRUPT.bak"
if exist "%BAK%" set "BAK=%DISK%.CORRUPT.bak2"
if exist "%BAK%" set "BAK=%DISK%.CORRUPT.bak3"
if exist "%BAK%" set "BAK=%DISK%.CORRUPT.bak4"

set "MOVEOK="
move /Y "%DISK%" "%BAK%" >nul 2>&1 && set "MOVEOK=1"
if defined MOVEOK echo  DONE - the broken disk is saved as: %BAK%
if not defined MOVEOK echo [X] Rename failed - the file is locked. Make sure QEMU and the launcher are fully closed, then run this file again.
if not defined MOVEOK pause
if not defined MOVEOK exit /b 4

echo.
echo  ============ NOW DO THIS ============
echo  1. Open AlightMotionPortable.exe and press START VM.
echo  2. The first boot is a clean install: Android boots,
echo     Alight Motion is reinstalled and optimized
echo     automatically. Wait a few minutes and do NOT close
echo     the window, even if the screen looks idle.
echo  3. Alight Motion opens by itself after Android home.
echo  4. After everything works you may delete the
echo     system.qcow2.CORRUPT.bak file to free disk space.
echo  =====================================
echo.
pause
exit /b 0
