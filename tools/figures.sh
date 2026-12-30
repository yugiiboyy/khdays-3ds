#!/bin/sh
# Eine Figur an Vexens Stelle in Szene 195: sh tools/figures.sh <Bildname> <Nummer hex, mi/ch/XX.z> [statt Nummer, 54 = hinten auf der Bank]
case "$ZWEI" in "") A=app/azahar-windows-msvc-2127.1.1;; 3) A=app3/azahar;; *) A=app2/azahar;; esac
T=../azahar/$A/user/sdmc/3ds/khdays
echo 195 > $T/bilder/szene.txt; echo "${3:-03} $2" > $T/bilder/figur.txt
python tools/play.py start 100 1001 0 > /dev/null
python tools/play.py do "w:700 A w:180 A w:180 A w:200 A w:100 left:6 w:20 A w:240" 0 $1 | grep "keine"
python tools/play.py do "w:500 su:4 w:10" 11 $1 | grep "keine"
python tools/play.py stop > /dev/null
rm -f $T/bilder/szene.txt $T/bilder/figur.txt
echo "== $2"; grep "Test: \|not found\|cannot\|fehlt\|geht nicht\|Absturz\|Modell: graphics/mi/ch" $T/log.txt | cut -c1-150
