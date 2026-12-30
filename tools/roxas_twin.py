"""Roxas mit zwei Schluesselschwertern: die Bewegungen, die ihm nach tools/kh2_pack.py noch fehlen, aus P_EX110.mset der eigenen ISO.
python tools/roxas_twin.py <.../3ds/khdays/kh2>...   (mehrfach moeglich: der alte Teil wird ersetzt)"""
import sys
from pathlib import Path
MARK = "\n# --- tools/roxas_twin.py ---\n"
TWIN = """b_bf_A002 1014
b_bf_A003 1014
b_bf_A003@12 1018 blend 8
b_bf_A009 1030 offset -0.8 -5.4 -42.4
b_bf_A010 1030 start_loop offset -0.8 -5.4 -42.4
b_bf_A011 1034 offset -0.8 -5.4 -42.4 to -0.8 -10.8 2.6
b_bf_A012 1164 finish blend 8
b_bf_A013 1172
b_bf_Ca003 1644 follow blend 8 loop_blend 32
b_bf_Ca004 1168
b_bf_Ca007 1162
b_bf_Ca008 1162
b_bf_D000 1038
"""
for target in sys.argv[1:]:
    for f in Path(target, "graphics/ba/ch/r2").glob("def*/mdl/*.motions.txt"):
        if "_ho_h" not in f.name:
            f.write_text(f.read_text(encoding="utf-8").split(MARK)[0].rstrip() + "\n" + MARK + TWIN, encoding="utf-8", newline="\n")
            print(f.parent.parent.name, f.name)
