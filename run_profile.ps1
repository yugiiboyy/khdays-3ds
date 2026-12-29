# Misst, wo der Hauptkern seine Zeit laesst: run_profile.ps1 [-Fast bild] [-Wait sekunden] [-Sample sekunden]
param([int]$Fast = 6500, [int]$Wait = 34, [int]$Sample = 14, [string]$Keys = (Get-Content "$PSScriptRoot\tools\keys_walk.txt" -Raw).Trim())
Set-Location $PSScriptRoot
$ini = "$PSScriptRoot\..\azahar\app\azahar-windows-msvc-2127.1.1\user\config\qt-config.ini"
$t = [IO.File]::ReadAllText($ini)
[IO.File]::WriteAllText($ini, ($t -replace 'use_gdbstub\\default=true', 'use_gdbstub\default=false' -replace 'use_gdbstub=false', 'use_gdbstub=true'))
$mark = "$PSScriptRoot\..\azahar\app\azahar-windows-msvc-2127.1.1\user\sdmc\3ds\khdays\profil.txt"
Set-Content $mark '1'
$job = Start-Job { param($d, $s, $w) Set-Location $d; python tools/profile.py $s $w 2>&1 } -ArgumentList $PSScriptRoot, $Sample, $Wait
try {
    ./run_azahar.ps1 -File "$PSScriptRoot\build\khdays.3dsx" -Seconds ($Wait + $Sample + 6) -Step 0 -Fast $Fast -Until 'nie' -Keys $Keys | Select-String 'Zeichnen|nach|Absturz' | Select-Object -Last 3
    Wait-Job $job -Timeout 5 | Out-Null; Receive-Job $job
} finally {
    Remove-Item $mark -ErrorAction SilentlyContinue
    [IO.File]::WriteAllText($ini, ([IO.File]::ReadAllText($ini) -replace 'use_gdbstub=true', 'use_gdbstub=false')); Remove-Job $job -Force
}
