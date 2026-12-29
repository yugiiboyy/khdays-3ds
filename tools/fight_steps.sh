# sh tools/fight_steps.sh <Name> "<Vorlauf>" "<Schritte>" <Bilder> : Kampf gegen Daemmerlinge, Vorlauf, dann Schritte mit Bildern
python tools/play.py start 300 1352 0 | grep "Bild" | head -1
python tools/play.py do "w:700 A w:180 A w:180 A w:200 A w:100 left:6 w:20 A w:560" 0 $1 | grep keine
python tools/play.py do "$2" 0 $1 | grep keine
python tools/play.py do "$3" $4 $1 | grep "keine\|Fehler"
python tools/play.py stop
