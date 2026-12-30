#!/bin/sh
# Bilder der genannten Gegnerklassen in Mission 1352 (dort geht es sofort los): sh tools/enemies.sh <Bildname> <Klasse hex>...
case "$ZWEI" in "") A=app/azahar-windows-msvc-2127.1.1;; 3) A=app3/azahar;; *) A=app2/azahar;; esac
T=../azahar/$A/user/sdmc/3ds/khdays
name=$1; shift
echo "$*" > $T/bilder/gegner.txt
python tools/play.py start 300 1352 0 | grep "Bild" | head -1
python tools/play.py do "w:700 A w:180 A w:180 A w:200 A w:100 left:6 w:20 A w:800" 1 $name | grep "Bild\|keine" | head -3
python tools/play.py do "w:30 L:4 w:40 su:20 w:20 su:20 w:20 Y w:30 Y w:30 A A A w:60" 7 $name | tail -1
python tools/play.py stop
rm $T/bilder/gegner.txt
grep "Gegner der\|Modell: graphics/Ms.*KH2\|Speicher: Heap\|vorerst\|freigegeben\|Absturz" $T/log.txt | tail -12
