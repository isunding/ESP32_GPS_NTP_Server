@echo off
rem Build + flash to COM port. For manual download mode hold BOOT, tap EN, release both first.
setlocal
cd /d "%~dp0"
title GPS Firmware Build + Flash
set "PY=python"
if exist "%USERPROFILE%\.workbuddy\binaries\python\versions\3.13.12\python.exe" set "PY=%USERPROFILE%\.workbuddy\binaries\python\versions\3.13.12\python.exe"
echo.
echo Press and HOLD BOOT, tap EN(RST) once, then release both to enter download mode...
echo.
"%PY%" -u "tools\build_progress.py" --upload --pause
exit /b %errorlevel%
