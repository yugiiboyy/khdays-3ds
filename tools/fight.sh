#!/bin/sh
# Emulator starten und bis in den ersten Kampf spielen: sh tools/fight.sh
python tools/play.py start 9 2 0 > /dev/null
python tools/play.py do "w:700 A w:180 A w:180 A w:200 A w:100 left:6 w:20 A w:800" > /dev/null
python tools/play.py do "80*(A w:16) w:200 start w:50" | tail -1
