@echo off
rem One-click co-op: host + guest on this PC, with live log consoles.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0Coop-Launch.ps1" -Mode both
