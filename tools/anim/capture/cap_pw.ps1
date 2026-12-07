param([string]$Out, [string]$Game, [int]$Seconds = 14, [string]$Wait = "guest stands 2.5 m")
# background capture of the host's game window (PrintWindow): never brings it to the front
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices;
public class PW { [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint f);
 [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L,T,R,B; }
 [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r); }
"@
$start = Get-Date
while ($true) {
    $log = Get-ChildItem "$Game\_appdata_\logs\*.log" | Sort-Object LastWriteTime | Select-Object -Last 1
    if ($log -and $log.CreationTime -gt $start.AddSeconds(-2) -and (Select-String -Path $log.FullName -Pattern $Wait -Quiet)) { break }
    if (((Get-Date) - $start).TotalSeconds -gt 240) { exit 1 }
    Start-Sleep -Milliseconds 300
}
$hp = Get-CimInstance Win32_Process -Filter "Name='xrEngine.exe'" | Where-Object { $_.ExecutablePath -like "$Game\*" -and $_.CommandLine -match "coop_listen" } | Select-Object -First 1
$p = Get-Process -Id $hp.ProcessId
$hw = $p.MainWindowHandle
$r = New-Object PW+RECT; [PW]::GetClientRect($hw, [ref]$r) | Out-Null
$w = $r.R - $r.L; $h = $r.B - $r.T
$bmp = New-Object System.Drawing.Bitmap $w, $h
$g = [System.Drawing.Graphics]::FromImage($bmp)
$t0 = Get-Date; $i = 0
while (((Get-Date) - $t0).TotalSeconds -lt $Seconds) {
    $dc = $g.GetHdc(); [PW]::PrintWindow($hw, $dc, 3) | Out-Null; $g.ReleaseHdc($dc)
    $bmp.Save(("{0}\f{1:D4}.jpg" -f $Out, $i), [System.Drawing.Imaging.ImageFormat]::Jpeg)
    $i++; Start-Sleep -Milliseconds 80
}
"$i frames ${w}x${h}"
