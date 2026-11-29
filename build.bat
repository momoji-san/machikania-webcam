@echo off
rem ============================================================
rem  build.bat - build minihttp.exe from minihttp.c
rem  Just double-click this file. It looks for MinGW gcc:
rem    1) gcc on PATH
rem    2) gcc.exe under C:\pico (the Pico build environment)
rem    3) common MinGW / MSYS2 locations
rem ============================================================
setlocal
cd /d %~dp0

set GCC=

where gcc >nul 2>nul
if %errorlevel%==0 set GCC=gcc

if not defined GCC (
  for /r "C:\pico" %%F in (gcc.exe) do if not defined GCC set GCC=%%F
)
if not defined GCC if exist "C:\MinGW\bin\gcc.exe" set GCC=C:\MinGW\bin\gcc.exe
if not defined GCC if exist "C:\msys64\mingw64\bin\gcc.exe" set GCC=C:\msys64\mingw64\bin\gcc.exe
if not defined GCC if exist "C:\msys64\ucrt64\bin\gcc.exe" set GCC=C:\msys64\ucrt64\bin\gcc.exe

if not defined GCC (
  echo gcc was not found.
  echo Please compile minihttp.c with MinGW gcc manually:
  echo   gcc -O2 -static -o minihttp.exe minihttp.c -lws2_32 -lshell32 -ladvapi32
  pause
  exit /b 1
)

echo Using: %GCC%
"%GCC%" -O2 -static -Wall -o minihttp.exe minihttp.c -lws2_32 -lshell32 -ladvapi32
if %errorlevel% neq 0 (
  echo Build FAILED.
  pause
  exit /b 1
)

echo.
echo Build OK: minihttp.exe
pause
endlocal
