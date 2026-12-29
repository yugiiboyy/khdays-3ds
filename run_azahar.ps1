# Startet ein .3dsx in Azahar, wartet auf eine Zeile im Protokoll und beendet genau diesen Prozess wieder.
param([string]$File, [string]$Log = 'log.txt', [string]$Until = 'Angehalten|Absturz', [int]$Seconds = 40, [string]$Shot = '', [string]$Keys = '', [int]$Step = 60, [int]$Fast = 0)
$a = "$PSScriptRoot\..\azahar\app\azahar-windows-msvc-2127.1.1"
$l = "$a\user\sdmc\3ds\khdays\$Log"
if (Test-Path $l) { Remove-Item $l }
$b = "$a\user\sdmc\3ds\khdays\bilder"
Remove-Item "$b\*.raw", "$b\tasten.txt" -ErrorAction SilentlyContinue
[IO.File]::WriteAllText("$b\an.txt", "$Step $Fast`n")
if ($Keys) { [IO.File]::WriteAllText("$b\tasten.txt", ($Keys -replace ';', "`n")) }
if (Get-Process azahar -ErrorAction SilentlyContinue) { 'Azahar laeuft schon, bitte erst beenden'; return }
$p = Start-Process "$a\azahar.exe" -ArgumentList $File -WorkingDirectory $a -PassThru
try {
for ($i = 0; $i -lt $Seconds; $i++) {
    Start-Sleep 1
    if ($p.HasExited) { break }
    if ((Test-Path $l) -and (Select-String -Path $l -Pattern $Until -Quiet)) { Start-Sleep 1; break }
}
"nach $i s, von selbst beendet: $($p.HasExited)"
if ($Shot -and -not $p.HasExited) {
    Add-Type -AssemblyName System.Drawing
    Add-Type 'using System; using System.Runtime.InteropServices; public class W { [StructLayout(LayoutKind.Sequential)] public struct R { public int L, T, Rr, B; } [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out R r); [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint f); }'
    $p.Refresh(); $r = New-Object W+R; [void][W]::GetWindowRect($p.MainWindowHandle, [ref]$r)
    $b = New-Object Drawing.Bitmap (($r.Rr - $r.L), ($r.B - $r.T)); $g = [Drawing.Graphics]::FromImage($b); $h = $g.GetHdc()
    [void][W]::PrintWindow($p.MainWindowHandle, $h, 2); $g.ReleaseHdc($h); $b.Save($Shot); "Bild: $Shot"
}
} finally { if (-not $p.HasExited) { Stop-Process -Id $p.Id } }
if (Test-Path $l) { Get-Content $l -Encoding utf8 | Select-Object -Last 60 } else { 'kein Protokoll' }
'--- Azahar'
Get-Content "$a\user\log\azahar_log.txt" -ErrorAction SilentlyContinue | Where-Object { $_ -match '<(Error|Critical)>' } | Select-Object -Last 12
