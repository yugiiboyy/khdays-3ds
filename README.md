# khdays-3ds

An unofficial, experimental native port of the DS game *Kingdom Hearts 358/2 Days* (USA or European version) to the **New Nintendo 3DS / New 2DS XL**, with optional combat, camera and menu changes in the style of *Kingdom Hearts II Final Mix*.

> **This repository contains source code and a few screenshots only.** No ROM, no models, no textures, no music, no videos, no fonts, no keys and no ready-made builds. You need your own legally obtained copies of the games. Please do not ask for game files or builds in the issues.

*Deutsch: Inoffizieller, experimenteller Port für den New 3DS. Hier liegen nur Quellcode und ein paar Screenshots, keine Spieldateien. Der Builder unter [Releases](https://github.com/yugiiboyy/khdays-3ds/releases/latest) baut den Port aus deinen eigenen Spielkopien und zeigt sein Fenster auf einem deutschen Windows auf Deutsch. Aufbau und einzelne Bauschritte: [docs/AUFBAU.md](docs/AUFBAU.md).*

## Status

Version 21 (30 December 2026). It runs on a real New 3DS, both as a homebrew program and as an installed title, including the HOME menu. Many checks were done only in the Azahar emulator, and not every mission, world or enemy has been tested. Local multiplayer has only been tested between two emulators. Slowdowns and errors are still possible. Back up your saves.

## Screenshots

Taken in the Azahar emulator with version 21. Models, menus and font are converted from the author's own game copies and are **not** part of this repository.

| | |
| --- | --- |
| ![Fight with a reaction command](docs/bilder/kampf-1.png) | ![Combo against Dusks](docs/bilder/kampf-2.png) |
| ![The Grey Area](docs/bilder/schloss.png) | ![Main menu](docs/bilder/menue.png) |
| ![Mission in Twilight Town](docs/bilder/twilight-town.png) | ![Shadows in a cutscene](docs/bilder/schattenlurche.png) |

## What it does

- Runs the game natively: 3D on the 3DS GPU, 2D on a second CPU core, 800 pixel wide output on the top screen
- Optional KH2-style combat for Roxas (dodge roll, guard and glide from the start, or only with the panels of Days): buffered inputs, dodge roll, guard, reaction commands, air recovery, ledge climbing, adjustable speed
- Portals in missions heal and work as save points; one save menu everywhere
- Coats and keychains that swing (calm, lively or off), moving shadows, softer transitions between motions
- Mission Mode over the local wireless of the 3DS (experimental)
- Optional KH2-style camera, target lock and D-pad command menu
- Can use character models, motions, menus and font converted from **your own** KH2 Final Mix copy
- Can play HD cutscenes with subtitles and an HD title screen converted from **your own** PC copy of HD 1.5+2.5
- Asks before skipping a cutscene, small FPS counter on the touch screen
- English and German menus
- All of it can be switched off in `3ds/khdays/optionen.txt` on the SD card (created on the first start; `sprache` is the language). The most asked for:
  - `kh2_kampf`: KH2-style combat, 1 on, 0 off
  - `kh2_faehigkeiten`: 1 gives dodge roll, guard, glide and air recovery from the start, 0 only once you have the panels. The input buffer and the combat flow stay.
  - `stoff`: coats and keychains, 0 stiff, 1 calm, 2 lively
  - `kh2_modelle`: KH2 characters, 1 on, 0 the originals of Days

Not included: Download Play, old 3DS support, Drive Forms. Enemies behave as in Days.

## What you need

- New 3DS or New 2DS XL that can run homebrew
- Your own dump of the DS game, USA or European version
- A Windows PC for the build, with the programs listed below
- Optional: your own KH2 Final Mix (PS2) image and your own PC copy of HD 1.5+2.5

## Build it yourself (Windows)

The builder turns your own game copies into a finished SD card folder. It contains no game files and never changes yours.

![Builder window](docs/bilder/builder.png)

1. Install these once (the window shows what is missing and links to each page):
   - [devkitPro](https://devkitpro.org/wiki/Getting_Started), in `C:\devkitPro`, with "3DS Development" selected
   - [Python](https://www.python.org/downloads/windows/) 3.12 or newer
   - [ffmpeg](https://ffmpeg.org/download.html), only for the parts that use the PC version
2. Download the builder ZIP from [Releases](https://github.com/yugiiboyy/khdays-3ds/releases/latest), unpack it and double-click `Builder.cmd`.
3. Choose your files, press "Build the port" and wait. If you cancel or something fails, the next run continues after the last finished step.
4. Copy the `3ds` folder from the `SD` folder to your SD card and start khdays from the Homebrew Launcher.
5. With the CIA option: copy the `cias` folder as well and install `cias/khdays.cia` with FBI. The `3ds` folder is still needed, because the game files stay there.

| What you own | What you get |
|---|---|
| Kingdom Hearts 358/2 Days, unmodified USA (YKGE) or European (YKGP) `.nds` | The port, with KH2-style combat, camera and controls. This is the only file you need. |
| + Kingdom Hearts II Final Mix for PS2 (`.iso`) | KH2 characters and motions |
| + the PC version of HD 1.5+2.5 ReMIX as well | KH2 menus, font, HD title screen |
| Nothing more, option "CIA for the HOME Menu" | An icon in the HOME Menu, with a plain banner. If you also chose the KH2 parts, you get a rotating 3D banner with Roxas from your own ISO. The title logo in it needs the PC version and the KH2 menus or HD scenes option. |
| PC version of HD 1.5+2.5 ReMIX, option "HD movie scenes" | HD movie scenes with subtitles, about 2.9 GB. Without them the normal DS scenes are shown. |

The menus of the port are in English or German. The USA copy is always built in English.

Good to know:

- The first build took about 15 minutes on a PC with 12 threads, without the HD movie scenes. Later ones take a few minutes at most.
- Allow about 3 GB of free disk space, or 10 GB with the HD movie scenes. The work folder needs a path without spaces.
- The builder downloads the source code of the two base projects from GitHub (about 35 MB), always the same tested commits. For the CIA option it also downloads [makerom](https://github.com/3DSGuy/Project_CTR) (0.3 MB) and checks its checksum.
- The CIA is built on your PC from your files. Please do not share it.
- The file `builder.log` in the work folder says what went wrong if a build fails.
- **USA copies:** the support follows the notes in khdays-port. It was tested with a European copy rearranged to the USA layout, not with a real USA copy yet. Reports are welcome.
- The motions of the "Nobody May Cry" mod seen in some screenshots are not included, because that mod is not ours to share.

The single steps, the memory layout and the test tools are described in [docs/AUFBAU.md](docs/AUFBAU.md) (German). Code comments are German too.

## Credits

- **Yokimitsuro and contributors**: [khdays-decomp](https://github.com/Yokimitsuro/khdays-decomp) and [khdays-port](https://github.com/Yokimitsuro/khdays-port). This project would not exist without their work.
- **devkitPro, libctru, citro3d** and the **Azahar** team
- Written by yugiiboyy with a lot of help from Claude, an AI coding assistant

## Licence

Own code: MIT, see [LICENSE](LICENSE). Parts of other projects: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

This is a non-commercial fan project. It is not affiliated with, endorsed by or connected to Square Enix, Disney, h.a.n.d. or Nintendo. All names and trademarks belong to their owners.
