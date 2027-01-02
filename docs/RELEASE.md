**Windows builder for the unofficial New 3DS / New 2DS XL port of Kingdom Hearts 358/2 Days.** You choose your own game copies in a window, press a button and get a finished SD card folder.

### How to use it

1. Download **KH-Days-3DS-builder-v22.zip** below (not "Source code") and unpack it.
2. Double-click `Builder.cmd`. The window shows which programs are missing: [devkitPro](https://devkitpro.org/wiki/Getting_Started) with "3DS Development", [Python](https://www.python.org/downloads/windows/) 3.12 or newer and, for the parts from the PC version, [ffmpeg](https://ffmpeg.org/download.html).
3. Choose your unmodified USA or European copy of Days and press "Build the port". The first build takes about 15 minutes on a PC with 12 threads, without the HD movie scenes.
4. Copy the result to your SD card.

Optional: KH2 characters and motions, KH2 menus and font, HD movie scenes, and a CIA for the HOME Menu with a rotating 3D banner. All of them are converted from your own copies of KH2 Final Mix (PS2) and HD 1.5+2.5 ReMIX (PC).

### New in v22

- Much shorter build: about 15 minutes instead of 40 on the same PC
- Finds ffmpeg in more places, and you can choose `ffmpeg.exe` yourself. Short network failures no longer stop the build.
- KH2 combat, early abilities (dodge roll, guard, glide) and swinging coats can be switched in the window and later in `optionen.txt`. Without the early abilities the KH2 input buffer and flow stay.
- The game catches up after slow frames, so crowded fights should no longer run in slow motion. Measured in an emulator, not on a console yet.
- Crossfades between camera cuts, no more white flicker beside the movies
- KH2 characters: calmer coats and keychains, no more warping close to the camera, the keyblade sits in the hand, Axel's ice cream pose, Demyx has his sitar, fixes in Agrabah (Abu, Jasmine)

### Good to know

- This download contains **no game files and no ready-made port**. Please do not ask for them, and please do not share what you build.
- Windows may warn about an unknown publisher, because the builder is not signed. It consists of readable scripts only, so you can check them first.
- The builder has not been tested with a real USA copy yet. If something fails, please open an issue with the last lines of `builder.log`.

---

**Deutsch:** ZIP herunterladen, entpacken und `Builder.cmd` doppelklicken. Auf einem deutschen Windows ist das Fenster deutsch. Du brauchst eine eigene, unveränderte Kopie von Days (USA oder Europa), alles andere ist freiwillig. Spieldateien und fertige Builds sind nicht enthalten.
