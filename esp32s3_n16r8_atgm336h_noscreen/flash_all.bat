@echo off
rem ESP32-S3 N16R8: whole-chip erase (demo NOT kept) + flash full firmware to COM3.
rem If auto download mode fails: hold BOOT, tap EN(RST), release BOOT -> then press a key below.
setlocal
cd /d "%~dp0"
title GPS Firmware Flash ESP32-S3 (Erase All)
echo.
echo 1) HOLD the BOOT button on the ESP32-S3.
echo 2) TAP the EN (RST) button once.
echo 3) RELEASE the BOOT button.
echo.
pause
set "PY=python"
if exist "%USERPROFILE%\.workbuddy\binaries\python\versions\3.13.12\python.exe" set "PY=%USERPROFILE%\.workbuddy\binaries\python\versions\3.13.12\python.exe"
"%PY%" -u "tools\flash_all.py" --manual --pause
exit /b %errorlevel%
