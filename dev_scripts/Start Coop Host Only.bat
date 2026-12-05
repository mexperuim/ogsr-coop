@echo off
rem Host for a friend joining over direct IP (they run "Start Coop Guest.bat" and enter your IP).
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0Coop-Launch.ps1" -Mode host
