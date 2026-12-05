@echo off
rem OGSR Gunslinger Addon co-op: starts the co-op game at the main menu ("Co-op" there to host or join).
rem The first time, it copies the game's own sound/upscaler DLLs from bin_x64 next to the co-op engine.
cd /d "%~dp0"
if not exist "bin_x64\xrEngine.exe" (
    echo Put the co-op files into your OGSR Gunslinger Addon folder ^(the one with bin_x64 and gamedata^).
    pause
    exit /b 1
)
for %%F in (OpenAL32.dll dbghelp.dll discord-rpc.dll ffx_fsr2_api_dx11_x64.dll ffx_fsr2_api_x64.dll nvngx_dlss.dll splash.png) do (
    if not exist "bin_x64_coop\%%F" if exist "bin_x64\%%F" copy /y "bin_x64\%%F" "bin_x64_coop\" >nul
)
start "" /D "%~dp0bin_x64_coop" "%~dp0bin_x64_coop\xrEngine.exe"
