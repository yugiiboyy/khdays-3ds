#!/bin/sh
# Bilder einer Zwischenszene aus ev/EV_S.p2: sh tools/scene.sh <Bildname> <Nummer>
[ -n "$ZWEI" ] && A=app2/azahar || A=app/azahar-windows-msvc-2127.1.1
T=../azahar/$A/user/sdmc/3ds/khdays
echo "$2" > $T/bilder/szene.txt
python tools/play.py start 100 1001 0 | grep Bild | head -1
python tools/play.py do "w:700 A w:180 A w:180 A w:200 A w:100 left:6 w:20 A w:700" 1 $1 | grep "keine" | head -3
python tools/play.py do "10*(w:90 A)" 7 $1 | tail -1
python tools/play.py stop; sleep 3
rm $T/bilder/szene.txt
grep "Szene\|Testszene\|Modell: graphics/mi/ch.*KH2\|Speicher: Heap\|vorerst\|freigegeben\|Absturz\|geht nicht\|kein Speicher" $T/log.txt | tail -12
