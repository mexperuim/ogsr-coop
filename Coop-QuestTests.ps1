<#
  OGSR co-op QUEST TESTS: runs each quest test in gamedata\scripts\coop_qtest.script as its own
  Coop-AutoTest.ps1 session (host + guest, the test's save, no save/rejoin stages) and prints one line per quest.

    .\Coop-QuestTests.ps1                    # every quest test
    .\Coop-QuestTests.ps1 -Only tolik,fox_flash
    .\Coop-QuestTests.ps1 -List              # just list them
    .\Coop-QuestTests.ps1 -Control           # quest items to the host instead: all must PASS (proves the tests)

  Result per quest:
    PASS   the quest moved on for the guest and its PDA matches the host's
    KNOWN  failed on a known co-op gap (the test says which); not a regression
    FAIL   a regression (or a test that needs fixing): see the line and the logs
  The summary also goes to _appdata_\coop_questtest_last.txt. Exit code: 0 = no FAIL.
#>
param(
    [string[]]$Only = @(),
    [int]$TimeoutSec = 90,   # watchdog per quest (a test ends as soon as it has a verdict)
    [switch]$List,
    [switch]$Control         # quest items go to the HOST: every test must PASS (checks the tests, not the co-op code)
)
$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$src = Join-Path $Root "gamedata\scripts\coop_qtest.script"
$text = [IO.File]::ReadAllText($src)
$defs = [ordered]@{}
foreach ($m in [regex]::Matches($text, '(?m)^Q\.(\w+)\s*=\s*\{\s*save\s*=\s*"([^"]*)"')) {
    $id = $m.Groups[1].Value
    $next = [regex]::Match($text.Substring($m.Index + 2), '(?m)^(Q\.|-- runner)')
    $body = $text.Substring($m.Index, $(if ($next.Success) { $next.Index + 2 } else { $text.Length - $m.Index }))
    $about = [regex]::Match($body, 'about\s*=\s*"([^"]*)"').Groups[1].Value
    $jump = [regex]::Match($body, '\bjump\s*=\s*"([^"]*)"').Groups[1].Value
    $defs[$id] = @{ Save = $m.Groups[2].Value; About = $about; Known = $body -match '(?m)^\s*known\s*='; Jump = $jump }
}
$want = @($Only | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
foreach ($w in $want) { if (-not $defs.Contains($w)) { throw "no quest test '$w' (tests: $($defs.Keys -join ', '))" } }
if ($List) { foreach ($k in $defs.Keys) { "{0,-16} {1}{2}" -f $k, $defs[$k].About, $(if ($defs[$k].Known) { "  [known gap]" }) }; exit 0 }

$rows = New-Object Collections.Generic.List[string]
$fails = 0
$t0 = Get-Date
foreach ($id in $defs.Keys) {
    if ($want.Count -and $want -notcontains $id) { continue }
    $d = $defs[$id]
    $save = Join-Path $Root "_appdata_\savedgames\$($d.Save).sav"
    if (-not (Test-Path $save)) { $rows.Add(("{0,-16} FAIL   save '{1}' missing" -f $id, $d.Save)); $fails++; continue }
    Write-Host "[quests] $id  ($($d.Save))" -ForegroundColor Cyan
    $extra = @{}; if ($Control) { $extra.HostExtra = @("-coop_qtest_host") }; if ($d.Jump) { $extra.JumpTo = $d.Jump }
    & (Join-Path $Root "Coop-AutoTest.ps1") -Save $d.Save -Quest $id -SoakSec $TimeoutSec -NoSaveCheck -NoReconnect @extra *> $null
    $rep = Get-Content (Join-Path $Root "_appdata_\coop_autotest_last.txt") -ErrorAction SilentlyContinue
    $qt = ($rep | Where-Object { $_ -match '^qt\s*:' } | Select-Object -First 1) -replace '^qt\s*:\s*', ''
    $stages = ($rep | Where-Object { $_ -match '^stages\s*:' } | Select-Object -First 1) -replace '^stages\s*:\s*', ''
    $status = if ($qt -match '^OK') { "PASS" } elseif ($qt -match 'known gap' -and -not $Control) { "KNOWN" } else { "FAIL" }
    if (-not $qt) { $qt = "no result ($stages)" }
    if ($status -eq "FAIL") { $fails++ }
    $rows.Add(("{0,-16} {1,-6} {2}" -f $id, $status, $qt))
    Write-Host ("[quests] {0,-16} {1}" -f $id, $status)
}
$out = @("=== OGSR CO-OP QUEST TESTS$(if ($Control) { ' (CONTROL: items to the host)' })  $($t0.ToString('yyyy-MM-dd HH:mm'))  ->  $(if ($fails) { "$fails FAIL" } else { 'no regressions' })") + $rows
$out | Set-Content (Join-Path $Root "_appdata_\coop_questtest_last.txt") -Encoding utf8
$out | ForEach-Object { Write-Host $_ }
exit $(if ($fails) { 1 } else { 0 })
