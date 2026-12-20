@echo off
setlocal
cd /d "%~dp0"

echo ============================================================
echo  Alight Motion Portable - Launcher v0.7.1
echo ============================================================
echo.

where x86_64-w64-mingw32-gcc >nul 2>&1
if errorlevel 1 (
  where x86_64-w64-mingw32-clang >nul 2>&1
  if errorlevel 1 (
    echo [ERROR] No MinGW-w64 / llvm-mingw toolchain found in PATH.
    echo Add the toolchain's bin folder to PATH and try again.
    pause
    exit /b 1
  )
  set CC=x86_64-w64-mingw32-clang
) else (
  set CC=x86_64-w64-mingw32-gcc
)

where x86_64-w64-mingw32-windres >nul 2>&1
if errorlevel 1 (
  echo [ERROR] x86_64-w64-mingw32-windres not found in PATH.
  pause
  exit /b 1
)

x86_64-w64-mingw32-windres icon.rc -O coff -o icon.o
if errorlevel 1 (
  echo [ERROR] windres failed.
  pause
  exit /b 1
)

%CC% launcher.c icon.o -std=gnu11 -O2 -s -municode -mwindows -static-libgcc ^
  -o "AlightMotionPortable_v0.7.1.exe" ^
  -lgdi32 -lmsimg32 -luser32 -lshell32 -lpsapi

if errorlevel 1 (
  echo.
  echo [ERROR] Compilation failed. No existing launcher EXE was modified.
  pause
  exit /b 1
)

echo.
echo [OK] Build complete:
echo %CD%\AlightMotionPortable_v0.7.1.exe
echo.
echo Copy this EXE into the portable root folder next to Assets, App,
echo Runtime, Tools, Data, Config and Logs.
echo.
pause
endlocal
