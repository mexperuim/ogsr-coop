@echo off
rem Two co-op windows side by side at the main menu (left and right half of the screen).
rem In one: Co-op -> Host, then load a game. In the other: Co-op -> Join, address 127.0.0.1.
start "" /D "%~dp0bin_x64_coop" "%~dp0bin_x64_coop\xrEngine.exe" -multi_instances -coop_tile left
start "" /D "%~dp0bin_x64_coop" "%~dp0bin_x64_coop\xrEngine.exe" -multi_instances -coop_tile right
