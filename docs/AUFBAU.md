# Days für New 3DS: Aufbau und Bau

## Mit dem Builder

`Builder.cmd` öffnet das Fenster (`builder/window.ps1`), die Arbeit macht `builder/build.py`. Ohne Fenster: `python builder/build.py auftrag.json`, der Aufbau der Datei steht oben in `build.py`. Der Builder arbeitet nur in seinem Arbeitsordner: Quellen der Grundprojekte, Zwischenstände, `builder.log` und das Ergebnis `SD/3ds/khdays`. In `schritte/` steht, woraus jeder fertige Schritt gemacht ist; ändert sich nichts daran, wird er übersprungen.

Sprache: Die Umwandler lesen `KHDAYS_LANG` (`de` oder `en`, `tools/language.py`), das Spiel `sprache` aus `optionen.txt`. Beides muss zusammenpassen.

US-Fassung (YKGE): dasselbe Programm wie die EU-Fassung, nur ab 0x02000c20 um 0x20 tiefer. `source/rom.c` verschiebt die Overlay-Tabelle, `source/start.c` das Hauptmodul. Geprüft nur mit einer entsprechend umgebauten EU-Kopie.

## Von Hand

Neben diesem Repo liegt der Ordner `khdays-port` (https://github.com/Yokimitsuro/khdays-port, Commit 2037f79a171524eafcf40a1d641b16da14667a64), darin unter `external/khdays-decomp` das Untermodul (Commit 93535afd7ca082f3d856bbf1cadae65be16d44ba). Vorher `build/tmp` anlegen.

Alles im Ordner dieses Repos, in einer Bash mit `C:/devkitPro/msys2/usr/bin` im Pfad:

1. `python tools/prepare3ds.py` (ca. 3 Minuten): bereitet den Spielcode auf, Ergebnis in `build/gen`. `--fix` wendet nur die eigenen Regeln auf ein vorhandenes Ergebnis an.
2. `python tools/port_sources.py`: übernimmt die Teile aus `khdays-port` nach `build/port`.
   Danach einmal `python tools/scene_table.py <days.nds> build/scenes.inc`: Erkennungstabelle der Zwischenszenen aus dem eigenen ROM, ohne sie baut Schritt 4 nicht.
3. `python tools/compile_game.py` (ca. 9 Minuten mit 12 Kernen): übersetzt den Spielcode. `make -f game.mk -k -j10` ergibt dasselbe, braucht aber rund dreimal so lang.
4. `make -f runtime.mk -j4`: übersetzt die 3DS-Laufzeit.
5. `sh link.sh`: linkt und baut `build/khdays.3dsx`.

`sh build_run.sh` erledigt die Schritte 3 bis 5 für geänderte Dateien und hält beim ersten Fehler an.

Optional als CIA: `MAKEROM=<Pfad zu makerom> sh cia.sh` baut `build/khdays.cia`. Das Banner macht vorher `tools/banner_own.py <kh2.iso> <Mare.hed oder -> <ffmpeg oder -> build/banner.bnr` (drehender Roxas aus der eigenen ISO, Schriftzug aus der PC-Fassung), mit dem Ziel `build/symbol.png` auch das Symbol; ohne ISO `tools/plain_banner.py art/banner.png build/banner.bnr`. Ein eigenes Symbol (`symbol/symbol.png`, 48 x 48) und Banner (`symbol/banner.bnr`) gehen vor, sie liegen nicht im Repo. `VERSION` ist die Titelversion (1027); makerom wirft bei einfachen Zahlen die Bits 4 bis 9 weg. `tools/banner.py`, `banner_model.py` und `banner3d.py` bauen ein Banner aus eigenen Bildern.

## KH2-Dateien

`python tools/kh2_pack.py <eigene KH2-FM-ISO> <SD>/3ds/khdays/kh2` holt Figuren und Bewegungen aus der ISO. Fehlt der Ordner, zeigt das Spiel seine eigenen Figuren. `--stoff` legt Stoffeinstellungen dazu, das ist ungetestet.

Weitere Umwandler, Aufruf jeweils in der ersten Zeile der Datei: `kh2_ui.py` (Menüteile und Schrift), `kh2_tones.py` (Menüklänge), `kh_faces.py` (Köpfe für die Lebensleiste), `kh2_mouths.py` (Mundbewegungen), `voices.py` (Stimmen der Tagebuchseiten), `title_hd.py` (Titelbild), `scene_table.py` mit Videos als Quelle, `subtitles.py` (Untertitel), `roxas_twin.py` (fehlende Bewegungen mit zwei Schlüsselschwertern), `film_ends.py` (schwarze Enden der Videos kürzen, danach neu bauen).

## Aufbau

| Ort | Inhalt |
| --- | --- |
| `source/` | eigene 3DS-Laufzeit: Speicher, Start, Overlays, Zeit, Bild, Eingabe, Protokoll |
| `source/gpu.c`, `fast2d.c`, `display.c` | 3D auf dem Grafikchip, 2D auf dem zweiten Kern, Bildausgabe |
| `source/sound.c` | Soundtreiber und Mischer |
| `source/kh2_combat.c` | Kampf nach Art von KH2; hängt sich per `--wrap` (`link.sh`) an Spielfunktionen. `#define KH2_TRACE` vor dem ersten `#include` protokolliert Zustände und Treffer |
| `source/hud.c` | Menüs und Anzeigen aus KH2 (`kh2/ui.bin`) |
| `source/ask.c`, `slots.h`, `saves.c`, `savepoint.c` | Speichermenü, Rückfragen, Portale als Speicherpunkte |
| `source/climb.c`, `sway.cpp` | Klettern an Kanten; schwingende Mäntel und Anhänger |
| `source/streams.c`, `tones.c`, `voice.c` | Musik von der Karte, Menüklänge, Stimmen |
| `source/net3ds.c` | Mehrspieler über den lokalen Funk (UDS) |
| `source/leave.c` | HOME-Menü, Zuklappen und geordnetes Beenden |
| `source/scenes.c`, `video.c` | HD-Szenen und Filme aus dem Ordner `video` |
| `source/camera.c` | KH2-Kamera und stufenloses Laufen (Rechnung: `runtime/camera` aus khdays-port) |
| `source/mods.c`, `mods_glue.cpp`, `alloc.cpp` | Anbindung der KH2-Figuren (`runtime/mods` aus khdays-port) und ihr Speicher |
| `source/services.c` | Dienste und Platzhalter; PC-Extras sind ohne Funktion |
| `tools/prepare3ds.py` | Aufbereitung des Spielcodes (nutzt `prepare.py` aus khdays-port, MIT) |
| `tools/fix_relocs.py` | nach dem Linken: feste DS-Adressen vor `3dsxtool` schützen |
| `tools/check_access.py` | sucht im Programm Zugriffe auf unverschobene DS-Adressen |
| `tools/check_protos.py` | vergleicht Funktionsdeklarationen von Spiel und Laufzeit |
| `tools/undefined.py` | fehlende und doppelte Namen |

## Speicher

DS-Adresse + 0x08000000, also Haupt-RAM bei 0x0A000000, Register bei 0x0C000000, VRAM bei 0x0E000000. Gegner-Overlays (DS 0x09000000) liegen bei 0x0F100000. Der Heap von libctru endet vor 0x09000000.

## Auf der Konsole

- Programm: `sdmc:/3ds/khdays/khdays.3dsx`, eigenes ROM: `sdmc:/3ds/khdays/days.nds`
- Einstellungen: `sdmc:/3ds/khdays/optionen.txt` wird beim ersten Start angelegt und erklärt jeden Schalter
- Protokoll: `sdmc:/3ds/khdays/log.txt`, das vom vorigen Start: `log_vorher.txt`
- Beenden: L+R+START
- Absturzadresse zuordnen: `arm-none-eabi-addr2line -f -e build/khdays.elf <pc>`

## Testen in Azahar

`run_azahar.ps1 -File build\khdays.3dsx -Step 60 -Keys "700 8 6;900 1 6"` startet das Programm, drückt Tasten (Bild, Taste als 3DS-Hexwert, Dauer), zeigt `log.txt` und beendet Azahar wieder. `python tools/show_frames.py ziel.png` macht aus den abgelegten Bildern eine Übersicht, `python tools/where.py` aus Absturzadressen Funktionsnamen. Der Testmodus ist nur aktiv, wenn `sdmc:/3ds/khdays/bilder/an.txt` existiert. Tastenfolgen bis ins erste Gelände: `tools/keys_walk.txt`.

Fernsteuerung: `python tools/play.py start [Tag Mission Skript]`, dann `do "w:60 A up:40 5*(A w:16)" [Zwischenbilder] [Name]` (Bilder nach `build/<Name>.png`), am Ende `stop`. Schnell zum ersten Kampf: `start 9 2 0`, dann `do "w:700 A w:180 A w:180 A w:200 A w:100 left:6 w:20 A w:800"` und `do "80*(A w:16) w:200 start w:50"`. `python tools/crash.py` zeigt Abstürze mit Funktionsnamen.

`sh tools/fight.sh` spielt bis in den ersten Kampf, `run_fight.ps1` misst dort das Tempo.

Testgepäck: Liegt `bilder/magie.txt` neben den Testschritten, hat Roxas vier Zauber und drei Items (`source/test_entry.c`).

Filme im Test: Liegt `bilder/filme.txt` da, laufen die Testschritte auch weiter, während ein Film oder die Rückfrage zum Überspringen das Spiel anhält (`source/ask.c`).

`python tools/title_hd.py <Mare.hed> <ffmpeg> <.../khdays/kh2>` baut das HD-Titelbild (`titel.bin`) aus dem eigenen Mare-Paket. `python tools/kh2_names.py <Wort>` sucht Namen in den KH2-Texten.
