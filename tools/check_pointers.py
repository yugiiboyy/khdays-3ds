"""Welche Zeiger auf DS-Code nach dem Laden eines Moduls uebrig bleiben, die die uebersetzten Startwerte (khdi) nicht ersetzen.

Aufruf: python tools/check_pointers.py programm.elf
"""
import bisect, collections, contextlib, io, os, re, struct, sys
elf = sys.argv[1]; sys.argv = sys.argv[:1]
with contextlib.redirect_stdout(io.StringIO()):
    exec(open("tools/check_sinit.py").read())
E = open(elf, "rb").read(); shoff = struct.unpack_from("<I", E, 0x20)[0]; es, en, ex = struct.unpack_from("<3H", E, 0x2E)
S = [struct.unpack_from("<10I", E, shoff + i * es) for i in range(en)]
name = lambda s: E[S[ex][4] + s[0]:E.index(b"\0", S[ex][4] + s[0])].decode()
sec = next(s for s in S if name(s) == "khdi"); cover = collections.defaultdict(list)
for at in range(sec[4], sec[4] + sec[5], 16):
    a, init, sz2, mod = struct.unpack_from("<IIIi", E, at)
    a = a - 0x0F100000 + 0x09000000 if a >= 0x0F100000 else a - 0x08000000
    cover[mod].append((a, a + sz2))
# Gegner-Overlays liegen im Programm an einem anderen Platz als auf dem DS
homes = {i: struct.unpack_from("<I", rom, tab + 32 * i + 4)[0] for i in range(size // 32)}
move = lambda i: 0x9000000 + (i - 114) * 0x10000 - homes[i] if 114 <= i <= 301 else 0
for m in list(cover):
    if m >= 0: cover[m] = [(a - move(m), b - move(m)) for a, b in cover[m]]
CFG = "../khdays-port/external/khdays-decomp/config/arm9"
def codes(path):
    head = open(path).read().split("\n\n")[0]
    return [(int(a, 16), int(b, 16)) for a, b, k in re.findall(r"start:(0x\w+) end:(0x\w+) kind:(\w+)", head) if k == "code"]
names = {}
for r, _, fs in os.walk(CFG):
    if "symbols.txt" in fs:
        m = re.search(r"ov(\d+)$", r.replace("\\", "/"))
        names[int(m[1]) if m else -1] = sorted((int(a, 16), n) for n, a in re.findall(r"^(\S+) kind:(?:data|bss)\S* addr:(0x\w+)", open(os.path.join(r, "symbols.txt")).read(), re.M))
def check(mod, base, image, delinks, mods):
    text, cov = codes(delinks), [c for m in mods for c in cover[m]]; left = []
    for o in range(0, len(image) - 3, 4):
        v = struct.unpack_from("<I", image, o)[0]; a = base + o
        if mod >= 0 and move(mod) and base <= v < base + len(image): v += move(mod)
        if v & ~1 in funcs and (funcs[v & ~1] & {mod, -1, -2}) and not any(s <= a < e for s, e in text) and not any(s <= a < e for s, e in cov):
            tabl = names.get(mod, []); i = bisect.bisect(tabl, (a, "~")) - 1
            left.append((a, v, tabl[i][1] if i >= 0 else "?", a - tabl[i][0] if i >= 0 else 0))
    return left
total = 0
def report(mod, left):
    global total; total += len(left)
    if mod == -1: print('  Hauptmodul:', [(hex(a), hex(v)) for a, v, n, o in left])
    g = collections.defaultdict(list)
    for a, v, n, off in left: g[n].append((hex(off), hex(v)))
    for n, l in g.items(): print(" Modul", mod, n, len(l), l[:4])
report(-1, check(-1, 0x02000000, plain, CFG + "/delinks.txt", (-1, -2, -3)))
for o in range(tab, tab + size, 32):
    i, r, ramsize, bss, s0, s1, fid, flags = struct.unpack_from("<8I", rom, o); a, b = struct.unpack_from("<II", rom, fat + fid * 8)
    d = rom[a:b]; d = blz(d) if flags >> 24 & 1 else d
    report(i, check(i, r, d, f"{CFG}/overlays/ov{i:03d}/delinks.txt", (i,)))
print(sum(map(len, cover.values())), "Startwerte;", total, "Zeiger auf DS-Code bleiben uebrig")
# --- Zeiger auf Daten: alle Verweise laut relocs.txt, die in Datenabschnitten liegen und nicht ersetzt werden
def data_relocs(mod, folder, mods):
    p = folder + "/relocs.txt"
    if not os.path.exists(p): return []
    text, cov = codes(folder + "/delinks.txt"), sorted(c for m in mods for c in cover[m]); out = []
    for a, k, t in re.findall(r"^from:(0x\w+) kind:(\w+)\S* (?:add:\S+ )?to:(0x\w+)", open(p).read(), re.M):
        a = int(a, 16)
        if k == "load" and not any(s <= a < e for s, e in text) and not any(s <= a < e for s, e in cov): out.append((a, int(t, 16)))
    return out
allrel = {-1: data_relocs(-1, CFG, (-1,)), -2: data_relocs(-2, CFG + "/itcm", (-2,)), -3: data_relocs(-3, CFG + "/dtcm", (-3,))}
for i in range(size // 32): allrel[i] = data_relocs(i, f"{CFG}/overlays/ov{i:03d}", (i,))
print("Verweise in Daten ohne Ersatz:", sum(map(len, allrel.values())), "in", sum(bool(v) for v in allrel.values()), "Modulen")
for m, v in allrel.items():
    if v: print("  ", m, len(v), [(hex(a), hex(b)) for a, b in v[:12]])
