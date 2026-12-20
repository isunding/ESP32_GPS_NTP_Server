@echo off
rem Build ESP32 GPS firmware with live progress in this console window.
setlocal
cd /d "%~dp0"
title GPS Firmware Build
set "PY=python"
if exist "%USERPROFILE%\.workbuddy\binaries\python\versions\3.13.12\python.exe" set "PY=%USERPROFILE%\.workbuddy\binaries\python\versions\3.13.12\python.exe"
"%PY%" -u "tools\build_progress.py" --pause
exit /b %errorlevel%
