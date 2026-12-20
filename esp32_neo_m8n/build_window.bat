@echo off
rem Open a NEW console window showing live build progress (progress bar + percentage).
setlocal
set "PY=python"
if exist "%USERPROFILE%\.workbuddy\binaries\python\versions\3.13.12\python.exe" set "PY=%USERPROFILE%\.workbuddy\binaries\python\versions\3.13.12\python.exe"
start "GPS Firmware Build" /D "%~dp0" cmd /k ""%PY%" -u tools\build_progress.py --pause"
exit /b 0
