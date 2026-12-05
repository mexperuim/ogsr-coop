@echo off
rem Starts the co-op version of the game at the main menu: open "Co-op" there to host or join.
rem Run it twice to play host and guest on one PC.
start "" /D "%~dp0bin_x64_coop" "%~dp0bin_x64_coop\xrEngine.exe" -multi_instances
