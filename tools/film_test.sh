#!/bin/sh
# Prueft den HD-Abspann: sh tools/film_test.sh   (Bilder: build/film.png aus dem Film, build/b5.png danach)
T=../azahar/app/azahar-windows-msvc-2127.1.1/user/sdmc/3ds/khdays; echo 1 > $T/bilder/abspann.txt; rm -f $T/bilder/film*.565
python tools/play.py start > /dev/null; python tools/play.py do "w:8200" 1 b4 | tail -1; python tools/play.py do "w:900" 5 b5 | tail -1
grep -n "Test\|Film\|Absturz\|Angehalten" $T/log.txt; grep "Modell:" $T/log.txt | cut -c12- | sort -u; python tools/play.py stop; rm $T/bilder/abspann.txt
python - <<'P'
import sys,array,glob; sys.path.insert(0,'tools')
from kh2view import png
fs=sorted(glob.glob('../azahar/app/*/user/sdmc/3ds/khdays/bilder/film*.565'))
ims=[array.array('H',open(f,'rb').read()) for f in fs]
if ims: png('build/film.png',[[((c>>11)*255//31,(c>>5&63)*255//63,(c&31)*255//31) for d in ims for c in (d[x*240+239-y] for x in range(400))] for y in range(240)])
P
