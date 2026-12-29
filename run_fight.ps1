# Misst das Tempo im ersten Kampf bei echter Geschwindigkeit: run_fight.ps1
$b = "$PSScriptRoot\..\azahar\app\azahar-windows-msvc-2127.1.1\user\sdmc\3ds\khdays\bilder"
[IO.File]::WriteAllText("$b\tag.txt", "9 2 0`n")
& "$PSScriptRoot\run_azahar.ps1" -File "$PSScriptRoot\build\khdays.3dsx" -Seconds 75 -Step 0 -Fast 5400 -Until 'Bild 60..:' -Keys (Get-Content "$PSScriptRoot\tools\keys_fight.txt" -Raw).Trim() |
    Select-String 'je Bild|nach|Absturz|KH2-Fig|Ton:|Takt:'
Remove-Item "$b\tag.txt"
