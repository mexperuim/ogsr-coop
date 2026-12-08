# Watches the system cursor clip while a test runs: prints a line whenever the cursor is confined to a rectangle smaller
# than the whole desktop (a game window grabbing it). Usage: start it in the background, run the test, stop it.
#   powershell -File tools\Watch-CursorClip.ps1 -Seconds 180
param([int]$Seconds = 180)
Add-Type @"
using System; using System.Runtime.InteropServices;
public class CC {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
  [DllImport("user32.dll")] public static extern bool GetClipCursor(out RECT r);
  [DllImport("user32.dll")] public static extern int GetSystemMetrics(int i);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
}
"@
$vx = [CC]::GetSystemMetrics(76); $vy = [CC]::GetSystemMetrics(77); $vw = [CC]::GetSystemMetrics(78); $vh = [CC]::GetSystemMetrics(79)
$end = (Get-Date).AddSeconds($Seconds); $grabs = 0; $last = ""
while ((Get-Date) -lt $end) {
    $r = New-Object CC+RECT; [CC]::GetClipCursor([ref]$r) | Out-Null
    $full = $r.L -le $vx -and $r.T -le $vy -and $r.R -ge ($vx + $vw) -and $r.B -ge ($vy + $vh)
    $now = if ($full) { "" } else { "$($r.L),$($r.T)-$($r.R),$($r.B)" }
    if ($now -ne $last) {
        $fg = [CC]::GetForegroundWindow(); $fpid = 0; [CC]::GetWindowThreadProcessId($fg, [ref]$fpid) | Out-Null
        $fp = Get-CimInstance Win32_Process -Filter "ProcessId=$fpid" -ErrorAction SilentlyContinue
        $who = if ($fp) { "$($fp.Name) pid $fpid $(if ($fp.CommandLine -match 'coop_listen') { '(host)' } elseif ($fp.CommandLine -match 'coop_connect') { '(guest)' })" } else { "pid $fpid" }
        if ($now) { $grabs++; "{0:HH:mm:ss} CURSOR CONFINED to {1}; window in front: {2}" -f (Get-Date), $now, $who } else { "{0:HH:mm:ss} cursor free" -f (Get-Date) }
        $last = $now
    }
    Start-Sleep -Milliseconds 200
}
"cursor watch done: confined $grabs time(s)"
