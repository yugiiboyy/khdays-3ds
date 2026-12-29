"""Sucht im gelinkten Programm Lade-/Speicherbefehle, deren Basis eine unverschobene DS-Adresse ist.

Aufruf: python tools/check_access.py programm.elf   (verfolgt Konstanten in Registern, Funktion fuer Funktion)
"""
import collections, re, struct, subprocess, sys
elf = sys.argv[1]
OD = "C:/devkitPro/devkitARM/bin/arm-none-eabi-objdump.exe"
data = open(elf, "rb").read()
shoff = struct.unpack_from("<I", data, 0x20)[0]; size, count = struct.unpack_from("<HH", data, 0x2E)
secs = [struct.unpack_from("<10I", data, shoff + i * size) for i in range(count)]
def word(a):
    for s in secs:
        if s[1] == 1 and s[3] <= a < s[3] + s[5]: return struct.unpack_from("<I", data, s[4] + a - s[3])[0]
bad = lambda a: 0x01FF8000 <= a < 0x08000000 or 0x09000000 <= a < 0x09FF8000
INS = re.compile(r"^\s*([0-9a-f]+):\t[0-9a-f ]+\t(\S+)(?:\t(.*))?$")
MEM = re.compile(r"\[(\w+)(?:, #(-?\d+))?\]")
found = collections.defaultdict(set); func = "?"; regs = {}
COND = "(?:eq|ne|cs|cc|mi|pl|vs|vc|hi|ls|ge|lt|gt|le)?"
for line in subprocess.Popen([OD, "-d", "--no-show-raw-insn", elf], stdout=subprocess.PIPE, text=True).stdout:
    if line.endswith(">:\n"): func = line.split("<")[1][:-3]; regs = {}; continue
    p = line.rstrip("\n").split("\t")
    if len(p) < 2 or ":" not in p[0]: continue
    op, args = p[1].strip(), p[2] if len(p) > 2 else ""
    args = args.split(";")[0].split("@")[0].strip()
    a = [x.strip() for x in args.split(",")]
    if re.match(r"(ldr|str|vldr|vstr|ldm|stm|ldrex|strex|swp)", op):
        m = MEM.search(args); base = None
        if m and m[1] in regs: base = (regs[m[1]] + int(m[2] or 0)) & 0xFFFFFFFF
        elif op[:3] in ("ldm", "stm") and a[0].rstrip("!") in regs: base = regs[a[0].rstrip("!")]
        if base is None:
            x = re.search(r"\[(\w+), (\w+)", args)
            if x: base = next((regs[r] for r in x.groups() if r in regs and bad(regs[r])), None)
        if base is not None and bad(base): found[func].add((op, hex(base)))
        if op.startswith("ldr"):
            regs.pop(a[0], None)
            if re.match("ldr" + COND + "$", op) and "[pc" in args or "\t; " in line and "[pc" in line:
                t = re.search(r"[;@] ([0-9a-f]+) ", line)
                v = word(int(t[1], 16)) if t else None
                if v is not None: regs[a[0]] = v
        elif op.startswith("ldm"):
            for r in re.findall(r"r\d+", args[args.find("{"):]): regs.pop(r, None)
        continue
    if op in ("bl", "blx"):
        for r in ("r0", "r1", "r2", "r3", "ip", "lr"): regs.pop(r, None)
        continue
    if not a or not re.match(r"(r\d+|ip|lr|fp|sl|sb|r9)$", a[0]): continue
    base = re.sub(r"(eq|ne|cs|cc|mi|pl|vs|vc|hi|ls|ge|lt|gt|le)$", "", op)
    if base in ("cmp", "cmn", "tst", "teq", "push", "b"): continue
    imm = lambda s: int(s[1:].split()[0]) if s.startswith("#") else regs.get(s)
    v = None
    try:
        if base in ("mov", "movs") and len(a) == 2: v = imm(a[1])
        elif base in ("add", "sub", "orr", "bic") and len(a) == 3:
            x, y = regs.get(a[1]), imm(a[2])
            if x is not None and y is not None: v = {"add": x + y, "sub": x - y, "orr": x | y, "bic": x & ~y}[base]
    except ValueError: v = None
    if v is None: regs.pop(a[0], None)
    else: regs[a[0]] = v & 0xFFFFFFFF
print(len(found), "Funktionen mit rohen DS-Adressen")
for f, s in sorted(found.items()): print("  ", f, sorted(s)[:4])
