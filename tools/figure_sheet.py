"""Uebersicht der Figurenpruefung: python tools/figure_sheet.py <ziel.png> <bild.png>...   (Ausschnitt um Vexens Platz, doppelt so gross)"""
import os, subprocess, sys
ff = os.environ["FF"]; files = sys.argv[2:]
args = [a for f in files for a in ("-i", f)]
cut = "".join(f"[{i}]crop=130:240:80:0,scale=260:480:flags=neighbor[a{i}];" for i in range(len(files)))
join = "".join(f"[a{i}]" for i in range(len(files))) + f"hstack=inputs={len(files)}" if len(files) > 1 else "[a0]copy"
subprocess.run([ff, "-v", "error", "-y", *args, "-filter_complex", cut + join, sys.argv[1]], check=True)
