@echo off
rem Whole-chip erase (no backup) + flash full firmware (bootloader/partitions/app) to COM3.
rem Steps: hold BOOT, tap EN(RST), release BOOT -> then press a key below.
setlocal
cd /d "%~dp0"
title GPS Firmware Flash (Erase All)
echo.
echo 1) HOLD the BOOT button on the ESP32.
echo 2) TAP the EN (RST) button once.
echo 3) RELEASE the BOOT button.
echo.
pause
set "PY=python"
if exist "%USERPROFILE%\.workbuddy\binaries\python\versions\3.13.12\python.exe" set "PY=%USERPROFILE%\.workbuddy\binaries\python\versions\3.13.12\python.exe"
"%PY%" -u "tools\flash_all.py" --pause
exit /b %errorlevel%
