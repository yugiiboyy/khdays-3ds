#!/bin/sh
# Uebersetzt Spiel und Laufzeit und linkt; bricht beim ersten Fehler ab: sh build_run.sh
export PATH=/c/devkitPro/msys2/usr/bin:$PATH
step() { "$@" > build/bau.txt 2>&1 || { grep -m12 "error\|Error\|undefined" build/bau.txt; echo "FEHLER: $*"; exit 1; }; }
step make.exe -f game.mk -j8
step make.exe -f runtime.mk -j8 "EXTRA=$EXTRA"
step sh link.sh
grep "3dsx$" build/bau.txt
