"""Zeigt den letzten Absturz aus Azahars Protokoll mit Funktionsnamen: python tools/crash.py"""
import os
import collections, glob, re, subprocess
log = glob.glob(os.environ.get("AZAHAR", os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../azahar")).replace("\\", "/") + "/app/*/user/log/azahar_log.txt")[0]
first, take = [], 0
for l in open(log, encoding="utf-8", errors="replace"): # nur der erste Absturz zaehlt, danach wiederholt er sich
    if "Exception Type" in l and not first: take = 60
    if take: first.append(l.rstrip()); take -= 1
print("\n".join(first[:12]) or "kein Absturz")
words = re.findall(r"\b0x([0-9A-F]{8})\b", " ".join(first[:12]))
stack = [("".join(reversed(b.split()))) for l in first[12:] for b in re.findall(r"((?:[0-9A-F]{2} ){3}[0-9A-F]{2})", l.split(":", 1)[-1])]
code = [w for w in words + stack if 0x100000 <= int(w, 16) < 0x700000][:40]
if code:
    out = subprocess.run(["C:/devkitPro/devkitARM/bin/arm-none-eabi-addr2line.exe", "-f", "-e", "build/khdays.elf"] + ["0x%x" % (int(w, 16) - 4) for w in code], capture_output=True, text=True).stdout.split("\n")[0::2]
    print(" ".join(f"{w[2:]}={n}" for w, n in zip(code, out)))
