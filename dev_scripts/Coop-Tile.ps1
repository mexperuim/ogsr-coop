<#
  Puts the running co-op game windows side by side (host left, guest right) on the main screen,
  so both can be watched at once. Run it any time while both games are open; run again to re-tile.
    .\Coop-Tile.ps1            # side by side, 16:9, vertically centred
    .\Coop-Tile.ps1 -Restore   # back to full screen size
#>
param([switch]$Restore)

Add-Type @'
using System; using System.Runtime.InteropServices;
public static class CoopTile {
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint f);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
}
'@
Add-Type -AssemblyName System.Windows.Forms

$exe = Join-Path (Split-Path -Parent $MyInvocation.MyCommand.Path) "bin_x64_coop\xrEngine.exe"
# host = the instance WITHOUT -coop_connect on its command line
$procs = Get-CimInstance Win32_Process -Filter "Name='xrEngine.exe'" | Where-Object { $_.ExecutablePath -eq $exe }
$hostP = $procs | Where-Object { $_.CommandLine -notmatch '-coop_connect' } | Select-Object -First 1
$guestP = $procs | Where-Object { $_.CommandLine -match '-coop_connect' } | Select-Object -First 1

$wa = [System.Windows.Forms.Screen]::PrimaryScreen.WorkingArea
$w = [int]($wa.Width / 2); $h = [int]($w * 9 / 16); $y = $wa.Y + [int](($wa.Height - $h) / 2)

$slot = 0
foreach ($p in $hostP, $guestP) {
    if (-not $p) { $slot++; continue }
    $hwnd = (Get-Process -Id $p.ProcessId).MainWindowHandle
    if ($hwnd -eq [IntPtr]::Zero) { $slot++; continue }
    [CoopTile]::ShowWindow($hwnd, 9) | Out-Null
    if ($Restore) { [CoopTile]::SetWindowPos($hwnd, [IntPtr]::Zero, 0, 0, [System.Windows.Forms.Screen]::PrimaryScreen.Bounds.Width, [System.Windows.Forms.Screen]::PrimaryScreen.Bounds.Height, 0x0040) | Out-Null }
    else { [CoopTile]::SetWindowPos($hwnd, [IntPtr]::Zero, $wa.X + $slot * $w, $y, $w, $h, 0x0040) | Out-Null }
    Write-Host ("[tile] {0} -> {1}" -f $(if ($slot -eq 0) { "HOST " } else { "GUEST" }), $(if ($Restore) { "full screen" } else { "x=$($wa.X + $slot * $w) ${w}x$h" }))
    $slot++
}
if (-not $hostP -and -not $guestP) { Write-Host "[tile] no co-op game windows running" }
