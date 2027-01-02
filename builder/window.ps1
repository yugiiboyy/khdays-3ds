# Fenster des Builders: Dateien auswaehlen, Knopf druecken, fertiger SD-Ordner. Die Arbeit macht build.py.
# -Job <auftrag.json> fuellt die Felder, -Press drueckt den Knopf, -Picture <png> speichert ein Bild (zum Pruefen), -Lang de|en
param([string]$Job, [switch]$Press, [string]$Picture, [string]$Lang = (Get-UICulture).TwoLetterISOLanguageName)
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
[Windows.Forms.Application]::EnableVisualStyles()
$ErrorActionPreference = 'Stop'
$de = $Lang -eq 'de'
function T($german, $english) { if ($de) { $german } else { $english } }

$settings = Join-Path $env:LOCALAPPDATA 'khdays-3ds-builder.json'
$steps = @{
    check = T 'Dateien und Programme prüfen' 'Checking files and programs'
    sources = T 'Quellcode von GitHub laden' 'Downloading source code from GitHub'
    prepare = T 'Spielcode vorbereiten' 'Preparing the game code'
    game = T 'Spiel übersetzen (dauert am längsten)' 'Compiling the game (longest step)'
    figures = T 'KH2-Figuren umwandeln' 'Converting KH2 characters'
    menus = T 'KH2-Menüs, Schrift und Titelbild umwandeln' 'Converting KH2 menus, font and title screen'
    videos = T 'HD-Filmszenen umwandeln' 'Converting HD movie scenes'
    runtime = T 'Port zusammenbauen' 'Linking the port'
    cia = T 'CIA für das HOME-Menü bauen' 'Building the CIA for the HOME Menu'
    finish = T 'SD-Ordner fertigstellen' 'Finishing the SD folder'
}
$errors = @{
    rom = T 'Die Days-Datei passt nicht. Gebraucht wird eine unveränderte USA- oder EU-Fassung (YKGE, YKGP).' 'This is not the right Days file. An unmodified USA or European copy (YKGE, YKGP) is needed.'
    iso = T 'Die KH2-ISO passt nicht. Gebraucht wird Kingdom Hearts II Final Mix für PS2.' 'This is not the right KH2 ISO. Kingdom Hearts II Final Mix for PS2 is needed.'
    pc = T 'Im Ordner der PC-Fassung fehlen Dateien. Wähle den Installationsordner von HD 1.5+2.5.' 'Files are missing from the PC version. Choose the install folder of HD 1.5+2.5.'
    tools = T 'Ein benötigtes Programm fehlt.' 'A required program is missing.'
    download = T 'Der Quellcode ließ sich nicht laden. Prüfe die Internetverbindung und versuche es erneut.' 'The source code could not be downloaded. Check your connection and try again.'
    space = T 'Auf dem Laufwerk des Arbeitsordners ist zu wenig Platz.' 'There is not enough free space on the work folder''s drive.'
    path = T 'Der Arbeitsordner darf keine Leerzeichen oder Umlaute enthalten und muss ein eigener Ordner sein.' 'The work folder must be a folder of its own, without spaces or special characters in its path.'
    build = T 'Beim Bauen ist ein Fehler aufgetreten. Ein neuer Versuch macht beim letzten fertigen Schritt weiter.' 'The build failed. Trying again continues after the last finished step.'
}

$form = New-Object Windows.Forms.Form -Property @{
    Text = 'KH Days 3DS Builder'; ClientSize = '700,720'; StartPosition = 'CenterScreen'; FormBorderStyle = 'FixedSingle'; MaximizeBox = $false
    Font = New-Object Drawing.Font('Segoe UI', 9.5); BackColor = 'White'; AutoScaleMode = 'None'
}
function Add-Control($type, $x, $y, $w, $h, $text) {
    $c = New-Object "Windows.Forms.$type" -Property @{ Left = $x; Top = $y; Width = $w; Height = $h; Text = $text }
    $form.Controls.Add($c); $c
}
$head = Add-Control Label 20 14 660 30 'KH Days 3DS Builder'
$head.Font = New-Object Drawing.Font('Segoe UI Semibold', 15)
$null = Add-Control Label 20 48 660 40 (T 'Baut den Port für New 3DS und New 2DS XL aus deinen eigenen Spielkopien. Deine Dateien werden nur gelesen, nie verändert.' 'Builds the port for New 3DS and New 2DS XL from your own game copies. Your files are only read, never changed.')

$fields = @{}
function Add-Field($key, $y, $label, $kind, $filter) {
    $null = Add-Control Label 20 ($y + 3) 200 22 $label
    $box = Add-Control TextBox 222 $y 360 25 ''
    $button = Add-Control Button 590 ($y - 1) 90 27 (T 'Wählen…' 'Browse…')
    $button.Tag = @{ box = $box; kind = $kind; filter = $filter }
    $button.Add_Click({
        $t = $this.Tag
        if ($t.kind -eq 'file') {
            $d = New-Object Windows.Forms.OpenFileDialog -Property @{ Filter = $t.filter }
            if ($d.ShowDialog($form) -eq 'OK') { $t.box.Text = $d.FileName }
        } else {
            $d = New-Object Windows.Forms.FolderBrowserDialog
            if ($d.ShowDialog($form) -eq 'OK') { $t.box.Text = $d.SelectedPath }
        }
    })
    $fields[$key] = @{ box = $box; button = $button }
}
Add-Field rom 98 (T 'Days, USA oder Europa (.nds)' 'Days, USA or Europe (.nds)') file 'Nintendo DS (*.nds)|*.nds'
$null = Add-Control Label 20 135 200 22 (T 'Sprache im Spiel' 'Language in the game')
$speech = Add-Control ComboBox 222 131 360 25 ''
$speech.DropDownStyle = 'DropDownList'
$null = $speech.Items.AddRange(@('English', $(T 'Deutsch (nur EU-Fassung)' 'Deutsch (European copy only)')))
$speech.SelectedIndex = [int]$de
$sep = Add-Control Label 20 168 660 22 (T 'Zusätzlich, jeweils freiwillig:' 'Extras, all optional:')
$sep.Font = New-Object Drawing.Font('Segoe UI Semibold', 9.5)
$checks = @{}
$checks.figures = Add-Control CheckBox 24 192 656 24 (T 'KH2-Figuren und -Bewegungen (braucht die KH2-ISO)' 'KH2 characters and motions (needs the KH2 ISO)')
$checks.menus = Add-Control CheckBox 24 218 656 24 (T 'KH2-Menüs, Schrift und HD-Titelbild (braucht KH2-ISO und PC-Fassung)' 'KH2 menus, font and HD title screen (needs the KH2 ISO and the PC version)')
$checks.videos = Add-Control CheckBox 24 244 656 24 (T 'HD-Filmszenen (braucht die PC-Fassung, etwa 2,9 GB mehr auf der SD-Karte)' 'HD movie scenes (needs the PC version, about 2.9 GB more on the SD card)')
$checks.cia = Add-Control CheckBox 24 270 656 24 (T 'Auch als CIA für das HOME-Menü (3D-Banner mit den KH2-Figuren; lädt makerom von GitHub)' 'Also as a CIA for the HOME Menu (3D banner with the KH2 characters; downloads makerom from GitHub)')
$game = Add-Control Label 20 302 660 22 (T 'Im Spiel (später in 3ds\khdays\optionen.txt änderbar):' 'In the game (can be changed later in 3ds\khdays\optionen.txt):')
$game.Font = New-Object Drawing.Font('Segoe UI Semibold', 9.5)
$play = [ordered]@{}
$play.combat = Add-Control CheckBox 24 325 170 24 (T 'Kampf wie in KH2' 'KH2 combat')
$play.abilities = Add-Control CheckBox 196 325 264 24 (T 'Rolle, Block, Gleiten von Anfang an' 'Dodge, block, glide from the start')
$play.cloth = Add-Control CheckBox 464 325 220 24 (T 'Mäntel und Ketten schwingen' 'Coats and chains swing')
foreach ($c in $play.Values) { $c.Checked = $true }
Add-Field iso 358 (T 'KH2 Final Mix, PS2 (.iso)' 'KH2 Final Mix, PS2 (.iso)') file 'PS2 (*.iso)|*.iso'
Add-Field pc 391 (T 'Ordner von HD 1.5+2.5 (PC)' 'HD 1.5+2.5 folder (PC)') folder ''
Add-Field work 424 (T 'Arbeitsordner' 'Work folder') folder ''

$tools = Add-Control Label 20 458 660 22 ''
$links = @(
    @{ key = 'python'; name = 'Python 3.12+'; url = 'https://www.python.org/downloads/windows/' },
    @{ key = 'dkp'; name = 'devkitPro (3DS Development)'; url = 'https://devkitpro.org/wiki/Getting_Started' },
    @{ key = 'ffmpeg'; name = 'ffmpeg'; url = 'https://ffmpeg.org/download.html' })
$x = 20
foreach ($l in $links) {
    $c = Add-Control LinkLabel $x 481 10 22 $l.name
    $c.AutoSize = $true; $c.Tag = $l.url
    $c.Add_LinkClicked({ Start-Process $this.Tag })
    $l.control = $c; $x += 215
}
$pick = Add-Control LinkLabel 540 481 10 22 (T 'ffmpeg.exe wählen…' 'Locate ffmpeg.exe…')
$pick.AutoSize = $true
$pick.Add_LinkClicked({
    $d = New-Object Windows.Forms.OpenFileDialog -Property @{ Filter = 'ffmpeg.exe|ffmpeg.exe' }
    if ($d.ShowDialog($form) -eq 'OK') { $state.picked = $d.FileName; Find-Programs }
})
$go = Add-Control Button 20 508 200 38 (T 'Port bauen' 'Build the port')
$go.Font = New-Object Drawing.Font('Segoe UI Semibold', 11)
$open = Add-Control Button 230 508 200 38 (T 'SD-Ordner öffnen' 'Open SD folder')
$open.Enabled = $false
$again = Add-Control Button 480 508 200 38 (T 'Programme neu suchen' 'Search programs again')
$status = Add-Control Label 20 554 660 40 ''
$bar = Add-Control ProgressBar 20 596 660 18 ''
$bar.Maximum = 1000
$log = Add-Control TextBox 20 622 660 84 ''
$log.Multiline = $true; $log.ReadOnly = $true; $log.ScrollBars = 'Vertical'; $log.BackColor = 'WhiteSmoke'
$log.Font = New-Object Drawing.Font('Consolas', 8.5)

$state = @{ python = ''; ffmpeg = ''; picked = ''; proc = $null; out = ''; at = 0; rest = ''; plan = @(); now = ''; share = 0.0; failed = $null; began = $null; cancel = $false }

$startPath = $env:PATH
# ffmpeg liegt nicht immer genau im PATH: manche tragen den Ordner darueber, die Datei selbst oder Anfuehrungszeichen ein
function Find-Ffmpeg {
    $places = @($state.picked) + @($env:PATH.Split(';') | ForEach-Object { [Environment]::ExpandEnvironmentVariables($_).Trim().Trim('"') } |
        Where-Object { $_ -match 'ffmpeg' } | ForEach-Object { $_; "$_\ffmpeg.exe"; "$_\bin\ffmpeg.exe"; "$_\*\bin\ffmpeg.exe" })
    $places += @(Get-Command ffmpeg.exe -All -ErrorAction SilentlyContinue | ForEach-Object Source)
    $places += "$env:LOCALAPPDATA\Microsoft\WinGet\Links\ffmpeg.exe", "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\*FFmpeg*\*\bin\ffmpeg.exe",
        "$env:USERPROFILE\scoop\shims\ffmpeg.exe", "$env:ProgramData\chocolatey\bin\ffmpeg.exe"
    foreach ($d in "$env:SystemDrive", $env:ProgramFiles, ${env:ProgramFiles(x86)}, "$env:USERPROFILE\Downloads", $env:USERPROFILE, "$PSScriptRoot\..") {
        $places += "$d\ffmpeg*\ffmpeg.exe", "$d\ffmpeg*\bin\ffmpeg.exe", "$d\ffmpeg*\*\bin\ffmpeg.exe"
    }
    $tried = @{}
    foreach ($place in $places) {
        if (-not $place -or $place -notlike '*.exe') { continue }
        foreach ($f in @(Get-Item $place -ErrorAction SilentlyContinue)) {
            if ($f.PSIsContainer -or $tried[$f.FullName]) { continue }
            $tried[$f.FullName] = $true
            try { $answer = & $f.FullName -hide_banner -version 2>$null | Select-Object -First 1 } catch { continue }
            if ("$answer" -like 'ffmpeg version*') { return $f.FullName }
        }
    }
    ''
}
function Find-Programs {
    # was beim Start galt, und was seither neu eingetragen wurde
    $env:PATH = $startPath + ';' + [Environment]::GetEnvironmentVariable('PATH', 'Machine') + ';' + [Environment]::GetEnvironmentVariable('PATH', 'User')
    $state.python = ''
    $found = @(Get-Command py.exe, python.exe -All -ErrorAction SilentlyContinue | ForEach-Object Source)
    $found += @(Get-Item "$env:LOCALAPPDATA\Programs\Python\Python3*\python.exe", "$env:LOCALAPPDATA\Python\bin\python.exe", "$env:ProgramFiles\Python3*\python.exe" -ErrorAction SilentlyContinue | ForEach-Object FullName)
    foreach ($p in $found) {
        # der Platzhalter des Microsoft Store ist 0 Byte gross und oeffnet nur den Store
        if ((Get-Item $p -ErrorAction SilentlyContinue).Length -eq 0) { continue }
        try { $real = & $p -c "import sys; print(sys.executable if sys.version_info >= (3, 12) else '')" } catch { continue }
        if ($real) { $state.python = "$real".Trim(); break }
    }
    $state.ffmpeg = Find-Ffmpeg
    $have = @{ python = [bool]$state.python; ffmpeg = [bool]$state.ffmpeg
               dkp = (Test-Path 'C:\devkitPro\devkitARM\bin\arm-none-eabi-g++.exe') -and (Test-Path 'C:\devkitPro\libctru\include\citro3d.h') }
    foreach ($l in $links) {
        $l.control.Text = $(if ($have[$l.key]) { [char]0x2713 } else { [char]0x2717 }) + ' ' + $l.name
        $l.control.LinkColor = if ($have[$l.key]) { 'ForestGreen' } else { 'Firebrick' }
    }
    $pick.Visible = -not $have.ffmpeg
    $missing = @($have.Values | Where-Object { -not $_ }).Count
    $tools.Text = if ($missing) { T 'Rot markierte Programme fehlen noch, ein Klick öffnet die Downloadseite (ffmpeg nur für PC-Teile):' 'Programs in red are missing, click to open the download page (ffmpeg: PC extras only):' }
                  else { T 'Alle benötigten Programme sind da:' 'All required programs are installed:' }
}
function Update-Fields {
    $busy = $null -ne $state.proc
    foreach ($c in @($checks.Values) + @($play.Values)) { $c.Enabled = -not $busy }
    if (-not $play.combat.Checked) { $play.abilities.Enabled = $false }
    $use = @{ rom = $true; work = $true; iso = $checks.figures.Checked -or $checks.menus.Checked; pc = $checks.menus.Checked -or $checks.videos.Checked }
    foreach ($k in $fields.Keys) { foreach ($c in $fields[$k].Values) { $c.Enabled = $use[$k] -and -not $busy } }
    # die US-Fassung hat kein Deutsch
    $us = $false
    try {
        $s = [IO.File]::OpenRead($fields.rom.box.Text)
        try { $b = New-Object byte[] 16; $us = $s.Read($b, 0, 16) -eq 16 -and [Text.Encoding]::ASCII.GetString($b, 12, 4) -eq 'YKGE' } finally { $s.Close() }
    } catch { }
    if ($us) { $speech.SelectedIndex = 0 }
    $speech.Enabled = -not $us -and -not $busy
    $again.Enabled = -not $busy
    $go.Text = if ($busy) { T 'Abbrechen' 'Cancel' } else { T 'Port bauen' 'Build the port' }
}
function Get-Job {
    [ordered]@{ rom = $fields.rom.box.Text.Trim(); iso = $fields.iso.box.Text.Trim(); pc = $fields.pc.box.Text.Trim(); work = $fields.work.box.Text.Trim().Replace('\', '/')
                ffmpeg = "$($state.ffmpeg)"; language = @('en', 'de')[$speech.SelectedIndex]; figures = $checks.figures.Checked; menus = $checks.menus.Checked; videos = $checks.videos.Checked; cia = $checks.cia.Checked
                combat = $play.combat.Checked; abilities = $play.abilities.Checked; cloth = $play.cloth.Checked }
}
function Set-Job($j) {
    foreach ($k in 'rom', 'iso', 'pc', 'work') { if ($j.$k) { $fields[$k].box.Text = "$($j.$k)".Replace('/', '\') } }
    foreach ($k in 'figures', 'menus', 'videos', 'cia') { $checks[$k].Checked = [bool]$j.$k }
    foreach ($k in @($play.Keys)) { if ($null -ne $j.$k) { $play[$k].Checked = [bool]$j.$k } }
    if ($j.ffmpeg) { $state.picked = "$($j.ffmpeg)" }
    $speech.SelectedIndex = [int]($j.language -eq 'de')
}
function Show-Error($code, $detail) {
    $status.ForeColor = 'Firebrick'
    $status.Text = $(if ($errors[$code]) { $errors[$code] } else { $errors.build })
    if ($detail) { $log.AppendText($detail + "`r`n") }
}
function Start-Build {
    $job = Get-Job
    if (-not $state.python) { return Show-Error tools 'Python 3.12+' }
    if (-not $job.rom) { return Show-Error rom '' }
    if (-not $job.work) { return Show-Error path '' }
    if (($job.figures -or $job.menus) -and -not $job.iso) { return Show-Error iso '' }
    if (($job.menus -or $job.videos) -and -not $job.pc) { return Show-Error pc '' }
    if (($job.menus -or $job.videos) -and -not $job.ffmpeg) { return Show-Error tools (T 'ffmpeg fehlt. Klicke auf „ffmpeg.exe wählen…“, falls es schon auf dem PC liegt.' 'ffmpeg is missing. Click "Locate ffmpeg.exe…" if it is already on this PC.') }
    $text = $job | ConvertTo-Json
    $utf8 = New-Object Text.UTF8Encoding($false)
    [IO.File]::WriteAllText($settings, $text, $utf8)
    $state.out = Join-Path $env:TEMP "khdays-builder-$PID.txt"
    [IO.File]::WriteAllText($state.out, '')
    $state.at = 0; $state.rest = ''; $state.plan = @(); $state.now = ''; $state.share = 0.0; $state.failed = $null; $state.cancel = $false; $state.began = Get-Date
    $env:PYTHONIOENCODING = 'utf-8'; $env:PYTHONUNBUFFERED = '1'
    $log.Clear(); $bar.Value = 0; $open.Enabled = $false
    $status.ForeColor = 'Black'; $status.Text = T 'Starte…' 'Starting…'
    $script = Join-Path $PSScriptRoot 'build.py'
    $state.proc = Start-Process $state.python -ArgumentList "`"$script`" `"$settings`"" -RedirectStandardOutput $state.out -WindowStyle Hidden -PassThru
    $null = $state.proc.Handle  # sonst fehlt spaeter der Rueckgabewert
    Update-Fields
}
function Stop-Build {
    if ($state.proc -and -not $state.proc.HasExited) {
        $state.cancel = $true
        & taskkill.exe /T /F /PID $state.proc.Id | Out-Null
    }
}
function Read-Output {
    $f = [IO.File]::Open($state.out, 'Open', 'Read', 'ReadWrite')
    try {
        $null = $f.Seek($state.at, 'Begin')
        $bytes = New-Object byte[] ($f.Length - $state.at)
        $n = $f.Read($bytes, 0, $bytes.Length)
    } finally { $f.Close() }
    # nur bis zum letzten Zeilenende lesen, damit kein Zeichen zerteilt wird
    $end = [Array]::LastIndexOf($bytes, [byte]10)
    if ($n -le 0 -or $end -lt 0) { return }
    $state.at += $end + 1
    foreach ($line in [Text.Encoding]::UTF8.GetString($bytes, 0, $end + 1).Split("`n")) {
        $line = $line.TrimEnd("`r")
        if ($line -match '^@plan (.+)') { $state.plan = @($Matches[1].Split(' ') | ForEach-Object { $a = $_.Split(':'); @{ key = $a[0]; weight = [double]$a[1] } }) }
        elseif ($line -match '^@schritt (\w+)') { $state.now = $Matches[1]; $state.share = 0.0; $log.AppendText($steps[$state.now] + "`r`n") }
        elseif ($line -match '^@teil ([\d.]+)') { $state.share = [double]::Parse($Matches[1], [Globalization.CultureInfo]::InvariantCulture) }
        elseif ($line -match '^@fehler (\w+) (.*)') { $state.failed = @{ code = $Matches[1]; text = $Matches[2] } }
    }
}
function Update-Progress {
    if (-not $state.proc) { return }
    $ended = $state.proc.HasExited
    Read-Output
    $all = 0.0; $done = 0.0; $before = $true; $number = 0; $i = 0
    foreach ($s in $state.plan) {
        $i++; $all += $s.weight
        if ($s.key -eq $state.now) { $done += $s.weight * $state.share; $before = $false; $number = $i } elseif ($before) { $done += $s.weight }
    }
    if ($number) {
        $bar.Value = [int](1000 * $done / $all)
        $time = (Get-Date) - $state.began
        $status.Text = '{0} {1}/{2}: {3}   ({4}:{5:00} h)' -f (T 'Schritt' 'Step'), $number, $state.plan.Count, $steps[$state.now], [int][math]::Floor($time.TotalHours), $time.Minutes
    }
    if (-not $ended) { return }
    $code = $state.proc.ExitCode; $state.proc = $null
    Update-Fields
    if ($state.cancel) { $status.Text = T 'Abgebrochen. Beim nächsten Mal geht es nach dem letzten fertigen Schritt weiter.' 'Cancelled. The next run continues after the last finished step.' }
    elseif ($code -eq 0 -and -not $state.failed) {
        $bar.Value = 1000; $open.Enabled = $true; $status.ForeColor = 'ForestGreen'
        $status.Text = T 'Fertig! Kopiere den Ordner „3ds“ auf deine SD-Karte und starte khdays im Homebrew Launcher.' 'Done! Copy the "3ds" folder to your SD card and start khdays from the Homebrew Launcher.'
        if ($checks.cia.Checked) { $status.Text = T 'Fertig! Kopiere die Ordner „3ds“ und „cias“ auf deine SD-Karte und installiere cias/khdays.cia mit FBI. Der Ordner „3ds“ wird weiter gebraucht.' 'Done! Copy the "3ds" and "cias" folders to your SD card and install cias/khdays.cia with FBI. The "3ds" folder is still needed.' }
    }
    elseif ($state.failed) { Show-Error $state.failed.code $state.failed.text }
    else { Show-Error build "Exit code $code, builder.log" }
    Remove-Item $state.out -ErrorAction SilentlyContinue
}

$fields.rom.box.Add_TextChanged({ Update-Fields })
foreach ($c in @($checks.Values) + @($play.Values)) { $c.Add_CheckedChanged({ Update-Fields }) }
$again.Add_Click({ Find-Programs })
$go.Add_Click({ if ($state.proc) { Stop-Build } else { Start-Build } })
$open.Add_Click({ Start-Process explorer.exe ('"' + (Join-Path $fields.work.box.Text 'SD') + '"') })
$form.Add_FormClosing({
    if ($state.proc) {
        $a = [Windows.Forms.MessageBox]::Show($form, (T 'Der Bau läuft noch. Wirklich beenden?' 'The build is still running. Quit anyway?'), $form.Text, 'YesNo')
        if ($a -eq 'Yes') { Stop-Build } else { $_.Cancel = $true }
    }
})
$timer = New-Object Windows.Forms.Timer -Property @{ Interval = 500 }
$timer.Add_Tick({
    try { Update-Progress } catch { $log.AppendText("$_`r`n") }
    if ($Picture -and -not $state.proc) { Save-Picture; $timer.Stop(); $form.Close() }
})
function Save-Picture {
    $b = New-Object Drawing.Bitmap $form.Width, $form.Height
    $form.DrawToBitmap($b, (New-Object Drawing.Rectangle 0, 0, $form.Width, $form.Height))
    $b.Save($Picture); $b.Dispose()
}
$form.Add_Shown({
    Find-Programs
    if ($Press) { $go.PerformClick() }
    $timer.Start()
})
$drive = Get-PSDrive -PSProvider FileSystem | Where-Object { $_.Free -gt 0 } | Sort-Object Free -Descending | Select-Object -First 1
$fields.work.box.Text = Join-Path $drive.Root 'khdays-builder'
$from = if ($Job) { $Job } else { $settings }
if (Test-Path $from) { try { Set-Job (Get-Content $from -Raw -Encoding UTF8 | ConvertFrom-Json) } catch { } }
Update-Fields
[void]$form.ShowDialog()
