#!/bin/sh
# Film einer Zwischenszene bis zum Ende: sh tools/film_end.sh <Bildname> <EV_S-Nummer>; zeigt, wie es danach weitergeht
[ -n "$ZWEI" ] && A=app2/azahar || A=app/azahar-windows-msvc-2127.1.1
T=../azahar/$A/user/sdmc/3ds/khdays
echo $2 > $T/bilder/szene.txt; touch $T/bilder/filme.txt
python tools/play.py start 100 1001 0 > /dev/null
python tools/play.py do "w:700 A w:180 A w:180 A w:200 A w:100 left:6 w:20 A w:700" 1 $1 | grep "keine"
python tools/play.py do "w:200" 2 $1 | grep "keine"
python tools/play.py stop > /dev/null
rm -f $T/bilder/szene.txt $T/bilder/filme.txt
sed -n '/Testszene/,$p' $T/log.txt | cut -c1-170 | head -40
