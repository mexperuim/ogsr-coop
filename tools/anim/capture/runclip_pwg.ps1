param([string]$Test, [string]$Name, [int]$Sec = 14)
$S = if ($env:COOP_CLIPS) { $env:COOP_CLIPS } else { Join-Path $env:TEMP "coop_clips" }; New-Item -ItemType Directory -Force $S | Out-Null
Get-Process xrEngine -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "C:\Games\OGSR Gunslinger Addon\*" } | Stop-Process -Force
New-Item -ItemType Directory -Force "$S\frames_$Name" | Out-Null
Remove-Item "$S\frames_$Name\*" -ErrorAction SilentlyContinue
$cap = Start-Job -ScriptBlock { param($S,$Sec,$N,$R) & powershell -NoProfile -ExecutionPolicy Bypass -File "$R\cap_pwg.ps1" -Out "$S\frames_$N" -Game "C:\Games\OGSR Gunslinger Addon" -Seconds $Sec -Wait "test invuse: inventory opened" } -ArgumentList $S,$Sec,$Name,$PSScriptRoot
Set-Location "C:\Games\OGSR Gunslinger Addon"
.\Coop-AutoTest.ps1 -Tests $Test -Save coop_autotest -SoakSec 30 -NoSaveCheck -NoReconnect *>&1 | Out-Null
Receive-Job $cap -Wait
$h = Get-ChildItem _appdata_\logs\*.log | Sort-Object LastWriteTime | Select-Object -Last 1
Select-String -Path $h.FullName -Pattern "uses \[|holds prop|FATAL|guest stands|ends its loop" | Select-Object -Last 6 | ForEach-Object { $_.Line }
