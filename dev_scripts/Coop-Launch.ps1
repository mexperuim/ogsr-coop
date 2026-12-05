<#
  OGSR Gunslinger Addon â€” co-op launcher / dev harness
  Runs the co-op engine build from bin_x64_coop with a live log console per instance.

  Modes:
    both    (default) host + guest on this PC. Guest is launched automatically
            once the host has opened the co-op port (= you started/loaded a game in the HOST window).
    host    host only: listens for a guest (-coop_listen)
    guest   guest only: connects to -HostAddress (use this on the second PC)
    nettest single instance self-test: its own client is routed through a real
            socket on 127.0.0.1 instead of the in-memory loopback; auto-starts a new game.

  Examples:
    .\Coop-Launch.ps1                          # host + guest, one PC
    .\Coop-Launch.ps1 -Mode host               # this PC hosts for a friend
    .\Coop-Launch.ps1 -Mode guest -HostAddress 192.168.1.50
    .\Coop-Launch.ps1 -Mode nettest            # transport self-test, no clicks needed
#>
param(
    [ValidateSet("both", "host", "guest", "nettest")]
    [string]$Mode = "both",
    [string]$HostAddress = "127.0.0.1",
    [int]$Port = 5445,
    [switch]$NoAutoStartGuest, # guest then needs New Game clicked manually
    [switch]$AutoStartHost,    # host auto-starts a NEW game instead of waiting for your click
    [switch]$NoTile,           # "both" mode: keep both windows full screen instead of side by side
    [switch]$Background        # started minimized by the .bat files: don't wait for Enter at the end
)

$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$Bin = Join-Path $Root "bin_x64_coop"
$Exe = Join-Path $Bin "xrEngine.exe"
# console command executed by "-start" (must stay the LAST engine argument)
$NewGameCmd = "server(all/single/alife/new)client(localhost)"

if (-not (Test-Path $Exe)) {
    Write-Host "[!] Not found: $Exe" -ForegroundColor Red
    Write-Host "    Build the engine and deploy it to bin_x64_coop first."
    Read-Host "Press Enter to exit"
    exit 1
}

# Close previous co-op instances (only ones started from bin_x64_coop â€” a regular
# game running from bin_x64 is left alone)
Get-Process xrEngine -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $Exe } | ForEach-Object {
    Write-Host "[i] Closing stale co-op instance (PID $($_.Id))"
    try { Stop-Process -Id $_.Id -Force -ErrorAction Stop } catch {}
}
# ...and the log consoles of earlier launches, so an old crash is never mistaken for a new one
Get-Process powershell -ErrorAction SilentlyContinue | Where-Object { $_.Id -ne $PID -and $_.MainWindowTitle -match '^COOP (HOST|GUEST|NETTEST)' } |
    ForEach-Object { try { Stop-Process -Id $_.Id -Force -ErrorAction Stop } catch {} }
# ...and earlier launcher windows still waiting for Enter
Get-CimInstance Win32_Process -Filter "Name='powershell.exe'" -ErrorAction SilentlyContinue |
    Where-Object { $_.ProcessId -ne $PID -and $_.CommandLine -match 'Coop-Launch\.ps1' } |
    ForEach-Object { try { Stop-Process -Id $_.ProcessId -Force -ErrorAction Stop } catch {} }
Start-Sleep -Milliseconds 500

# The guest gets its own profile folder (_appdata_guest_) so logs, user.ltx and
# saves never collide with your real profile.
$GuestFs = Join-Path $Root "fsgame_guest.ltx"
if (-not (Test-Path $GuestFs)) {
    (Get-Content (Join-Path $Root "fsgame.ltx")) | ForEach-Object { $_ -replace '_appdata_\\', '_appdata_guest_\' } | Set-Content $GuestFs -Encoding ascii
    Write-Host "[i] Created fsgame_guest.ltx"
}
$GuestAppData = Join-Path $Root "_appdata_guest_"
New-Item -ItemType Directory -Force (Join-Path $GuestAppData "logs") | Out-Null
if ((Test-Path (Join-Path $Root "_appdata_\user.ltx")) -and -not (Test-Path (Join-Path $GuestAppData "user.ltx"))) {
    Copy-Item (Join-Path $Root "_appdata_\user.ltx") (Join-Path $GuestAppData "user.ltx")
    Write-Host "[i] Copied your user.ltx (keybinds/video) to the guest profile"
}

function Start-LogConsole([string]$Title, [string]$LogDir) {
    $cmd = @"
`$host.UI.RawUI.WindowTitle = '$Title'
Write-Host '================= $Title =================' -ForegroundColor Cyan
Write-Host 'Waiting for the game to create its log file...'
`$t0 = (Get-Date).AddSeconds(-2)
`$f = `$null
while (-not `$f) {
    Start-Sleep -Milliseconds 500
    `$f = Get-ChildItem '$LogDir' -Filter *.log -ErrorAction SilentlyContinue | Where-Object { `$_.CreationTime -gt `$t0 } | Sort-Object CreationTime -Descending | Select-Object -First 1
}
Write-Host ('Log: ' + `$f.FullName) -ForegroundColor Green
Get-Content `$f.FullName -Wait -Tail 0
"@
    $enc = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($cmd))
    # minimized: the log console sits in the taskbar instead of covering the game windows
    Start-Process powershell -WindowStyle Minimized -ArgumentList "-NoProfile", "-ExecutionPolicy", "Bypass", "-NoExit", "-EncodedCommand", $enc
}

function Start-Instance([string]$Title, [string[]]$GameArgs, [string]$LogDir) {
    Start-LogConsole $Title $LogDir
    Start-Sleep -Milliseconds 300
    Write-Host "[i] Launching $Title : xrEngine.exe $($GameArgs -join ' ')" -ForegroundColor Green
    Start-Process -FilePath $Exe -WorkingDirectory $Bin -ArgumentList $GameArgs | Out-Null
}

function Wait-HostPort([int]$UdpPort, [int]$TimeoutSec = 900) {
    Write-Host ""
    Write-Host "[>>] Waiting for the HOST to open UDP port $UdpPort ..." -ForegroundColor Yellow
    Write-Host "     (Start a NEW GAME or LOAD a save in the HOST game window - the guest launches by itself after that.)" -ForegroundColor Yellow
    $t0 = Get-Date
    while (((Get-Date) - $t0).TotalSeconds -lt $TimeoutSec) {
        $ep = Get-NetUDPEndpoint -LocalPort $UdpPort -ErrorAction SilentlyContinue
        if ($ep) { return $true }
        Start-Sleep -Seconds 2
    }
    return $false
}

$portArgs = @()
if ($Port -ne 5445) { $portArgs = @("-coop_port", "$Port") }

$hostLogDir = Join-Path $Root "_appdata_\logs"
$guestLogDir = Join-Path $GuestAppData "logs"

switch ($Mode) {
    "nettest" {
        $args_ = @("-multi_instances", "-coop_nettest") + $portArgs + @("-start", $NewGameCmd)
        Start-Instance "COOP NETTEST (single instance, socket self-test)" $args_ $hostLogDir
        Write-Host ""
        Write-Host "[i] Self-test running - fully automatic, no clicks needed." -ForegroundColor Cyan
        Write-Host "    Watch the log console for: 'XRNET: listening', 'XRNET: peer [2] connected',"
        Write-Host "    'client : connection accepted' and 'End of synchronization'."
    }
    "host" {
        $args_ = @("-multi_instances", "-coop_listen") + $portArgs
        if ($AutoStartHost) { $args_ += @("-start", $NewGameCmd) }
        Start-Instance "COOP HOST" $args_ $hostLogDir
        Write-Host ""
        Write-Host "[i] HOST: start a new game or load a save. A guest can join once you are in-game." -ForegroundColor Cyan
        Write-Host "    Your guest connects to this PC's IP, UDP port $Port (allow it in Windows Firewall)."
    }
    "guest" {
        $args_ = @("-multi_instances", "-fsltx", "fsgame_guest.ltx", "-coop_connect", $HostAddress) + $portArgs
        if (-not $NoAutoStartGuest) { $args_ += @("-start", $NewGameCmd) }
        Start-Instance "COOP GUEST -> $HostAddress" $args_ $guestLogDir
        Write-Host ""
        Write-Host "[i] GUEST: connecting to $HostAddress`:$Port during level load." -ForegroundColor Cyan
    }
    "both" {
        $tileHost = @(); $tileGuest = @()
        if (-not $NoTile) { $tileHost = @("-coop_tile", "left"); $tileGuest = @("-coop_tile", "right") }
        # -coop_trace: NPC positions, deaths and bodies in both logs every 5 s (cheap; lets bugs be traced after a playtest)
        $hostArgs = @("-multi_instances", "-coop_listen", "-coop_trace") + $portArgs + $tileHost
        if ($AutoStartHost) { $hostArgs += @("-start", $NewGameCmd) }
        Start-Instance "COOP HOST" $hostArgs $hostLogDir

        if (-not (Wait-HostPort $Port)) {
            Write-Host "[!] Timed out waiting for the host to open the port. Guest not launched." -ForegroundColor Red
            Read-Host "Press Enter to exit"
            exit 1
        }
        Write-Host "[OK] Host is in-game and listening - launching guest." -ForegroundColor Green

        $guestArgs = @("-multi_instances", "-fsltx", "fsgame_guest.ltx", "-coop_connect", "127.0.0.1", "-coop_trace") + $portArgs + $tileGuest
        if (-not $NoAutoStartGuest) { $guestArgs += @("-start", $NewGameCmd) }
        Start-Instance "COOP GUEST (this PC)" $guestArgs $guestLogDir
        Write-Host ""
        if ($NoTile) { Write-Host "[i] Both instances are full screen - use Alt+Tab to switch between them." -ForegroundColor Cyan }
        else { Write-Host "[i] Host renders on the LEFT half of the screen, guest on the RIGHT (-NoTile for full screen)." -ForegroundColor Cyan }
    }
}

Write-Host ""
Write-Host "[i] See COOP_README.txt for in-game instructions and current limitations."
if (-not $Background) { Read-Host "Press Enter to close this window (games keep running)" }

