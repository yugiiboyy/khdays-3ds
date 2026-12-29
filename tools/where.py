"""Macht aus Adressen im Protokoll Funktionsnamen: python tools/where.py [log.txt]"""
import os
import glob, re, subprocess, sys
log = sys.argv[1] if len(sys.argv) > 1 else glob.glob(os.environ.get("AZAHAR", os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../azahar")).replace("\\", "/") + "/app/*/user/sdmc/3ds/khdays/log.txt")[0]
lines = [l for l in open(log, encoding="utf-8", errors="replace") if re.search("Absturz|Aufrufe|wartet nicht|Funktion", l)]
for l in lines[-8:]:
    print(l.strip()[:60]); a = [x for x in re.findall(r"\b0*([1-9a-f][0-9a-f]{5})\b", l) if 0x100000 <= int(x, 16) < 0xA00000]
    if a:
        o = subprocess.run(["C:/devkitPro/devkitARM/bin/arm-none-eabi-addr2line.exe", "-f", "-e", "build/khdays.elf"] + ["0x%x" % (int(x, 16) - 4) for x in a], capture_output=True, text=True).stdout.split("\n")[0::2]
        print("   ", " < ".join(o))
