#!/bin/sh
# Baut build/khdays.cia aus dem fertigen build/khdays.elf: MAKEROM=<Pfad zu makerom> sh cia.sh
# symbol/banner.bnr (eigenes Banner, tools/banner3d.py) ist freiwillig und liegt nicht im Repo.
/c/devkitPro/devkitARM/bin/arm-none-eabi-strip.exe -o build/khdays_cia.elf build/khdays.elf || exit 1
BANNER=; [ -f symbol/banner.bnr ] && BANNER="-banner symbol/banner.bnr"
"${MAKEROM:-makerom}" -f cia -target t -exefslogo -o build/khdays.cia -rsf cia.rsf -elf build/khdays_cia.elf -icon build/khdays.smdh $BANNER -ver ${VERSION:-1024} || exit 1
ls -la build/khdays.cia
