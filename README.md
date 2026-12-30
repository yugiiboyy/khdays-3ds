# khdays-3ds

An unofficial, experimental native port of the DS game *Kingdom Hearts 358/2 Days* (EU version) to the **New Nintendo 3DS / New 2DS XL**, with optional combat, camera and menu changes in the style of *Kingdom Hearts II Final Mix*.

> **This repository contains source code and a few screenshots only.** No ROM, no models, no textures, no music, no videos, no fonts, no keys and no ready-made builds. You need your own legally obtained copies of the games. Please do not ask for game files or builds in the issues.

*Deutsch: Inoffizieller, experimenteller Port für den New 3DS. Hier liegen nur Quellcode und ein paar Screenshots, keine Spieldateien. Aufbau und Bauanleitung: [docs/AUFBAU.md](docs/AUFBAU.md).*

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
- Optional KH2-style combat for Roxas: buffered inputs, dodge roll, guard, reaction commands, air recovery, ledge climbing, adjustable speed
- Portals in missions heal and work as save points; one save menu everywhere
- Coats and keychains that swing, moving shadows, softer transitions between motions
- Mission Mode over the local wireless of the 3DS (experimental)
- Optional KH2-style camera, target lock and D-pad command menu
- Can use character models, motions, menus and font converted from **your own** KH2 Final Mix copy
- Can play HD cutscenes with subtitles and an HD title screen converted from **your own** PC copy of HD 1.5+2.5
- Asks before skipping a cutscene, small FPS counter on the touch screen
- All of it can be switched off in `optionen.txt`

Not included: Download Play, old 3DS support, Drive Forms. Enemies behave as in Days.

## What you need

- New 3DS or New 2DS XL that can run homebrew
- Your own EU dump of the DS game
- Windows, [devkitPro](https://devkitpro.org) with devkitARM, libctru and citro3d, Python 3, ffmpeg for the videos
- Optional: your own KH2 Final Mix (PS2) image and your own PC copy of HD 1.5+2.5

## Building

Put three folders next to each other and use exactly these versions of the two base projects:

```
your-folder/
  khdays-decomp/   https://github.com/Yokimitsuro/khdays-decomp  commit 93535afd7ca082f3d856bbf1cadae65be16d44ba
  khdays-port/     https://github.com/Yokimitsuro/khdays-port    commit 2037f79a171524eafcf40a1d641b16da14667a64
  khdays-3ds/      this repository
```

The steps, the memory layout, the converters and the test tools are described in [docs/AUFBAU.md](docs/AUFBAU.md) (German). Code comments are German too. The full build has only been run on the author's PC so far, so reports about missing steps are welcome.

## Credits

- **Yokimitsuro and contributors**: [khdays-decomp](https://github.com/Yokimitsuro/khdays-decomp) and [khdays-port](https://github.com/Yokimitsuro/khdays-port). This project would not exist without their work.
- **devkitPro, libctru, citro3d** and the **Azahar** team
- Written by yugiiboyy with a lot of help from Claude, an AI coding assistant

## Licence

Own code: MIT, see [LICENSE](LICENSE). Parts of other projects: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

This is a non-commercial fan project. It is not affiliated with, endorsed by or connected to Square Enix, Disney, h.a.n.d. or Nintendo. All names and trademarks belong to their owners.
