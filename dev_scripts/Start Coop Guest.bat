@echo off
rem Join a host over direct IP.
set /p HOSTIP=Host IP address:
if "%HOSTIP%"=="" set HOSTIP=127.0.0.1
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0Coop-Launch.ps1" -Mode guest -HostAddress %HOSTIP%
