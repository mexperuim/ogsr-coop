@echo off
rem Build the co-op engine: Release x64, one project at a time, all cores but one for the compiler.
rem TEMP is kept inside the repo so no user name ends up in the build (xrEngine.pdb).
setlocal
set NoDefaultCurrentDirectoryInExePath=
set ROOT=%~dp0
set TEMP=%ROOT%_build_tmp
set TMP=%TEMP%
if not exist "%TEMP%" mkdir "%TEMP%"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" > nul 2>&1
set /a CORES=%NUMBER_OF_PROCESSORS%-1
if %CORES% LSS 1 set CORES=1
msbuild "%ROOT%engine\Engine.sln" /p:Configuration=Release /p:Platform=x64 /m:1 /p:CL_MPCount=%CORES% /v:minimal /nologo
set BUILDERR=%ERRORLEVEL%
echo BUILD EXIT: %BUILDERR%
exit /b %BUILDERR%
