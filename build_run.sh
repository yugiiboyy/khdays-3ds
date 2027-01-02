#!/bin/sh
# Uebersetzt Spiel und Laufzeit und linkt; bricht beim ersten Fehler ab: sh build_run.sh
export PATH=/c/devkitPro/msys2/usr/bin:$PATH
step() { "$@" > build/bau.txt 2>&1 || { grep -m12 "error\|Error\|undefined" build/bau.txt; echo "FEHLER: $*"; exit 1; }; }
# Andere Schalter als beim letzten Mal: die Dateien mit #ifdef KH... neu uebersetzen, sonst bliebe Testcode darin
if [ "$EXTRA" != "$(cat build/schalter.txt 2>/dev/null)" ] || [ ! -f build/schalter.txt ]; then
    grep -rlE "^#ifn?def KH|KH_SLOW_2D" source build/port --include=*.c --include=*.cpp | xargs touch
    echo "$EXTRA" > build/schalter.txt
fi
step python tools/compile_game.py
step make.exe -f runtime.mk -j8 "EXTRA=$EXTRA"
step sh link.sh
grep "3dsx$" build/bau.txt
