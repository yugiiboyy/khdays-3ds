#!/bin/sh
# Baut build/khdays.cia aus dem fertigen build/khdays.elf: MAKEROM=<Pfad zu makerom> sh cia.sh
# Banner: tools/banner_own.py (3D, aus der eigenen KH2-ISO) oder python tools/plain_banner.py art/banner.png build/banner.bnr; symbol/banner.bnr (eigenes, nicht im Repo) geht vor.
/c/devkitPro/devkitARM/bin/arm-none-eabi-strip.exe -o build/khdays_cia.elf build/khdays.elf || exit 1
BANNER=
for b in build/banner.bnr symbol/banner.bnr; do [ -f $b ] && BANNER="-banner $b"; done
"${MAKEROM:-makerom}" -f cia -target t -exefslogo -o build/khdays.cia -rsf cia.rsf -elf build/khdays_cia.elf -icon build/khdays.smdh $BANNER -ver ${VERSION:-1027} || exit 1
ls -la build/khdays.cia
