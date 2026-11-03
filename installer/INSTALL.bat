@echo off
rem Installs Jimmy Mixer for your Windows account only. No admin rights needed.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0Install-JimmyMixer.ps1"
echo.
pause
