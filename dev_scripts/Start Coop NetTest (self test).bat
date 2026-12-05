@echo off
rem Single-instance transport self-test: the game's own client is routed through
rem a real socket on 127.0.0.1. Fully automatic - no clicks needed.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0Coop-Launch.ps1" -Mode nettest
