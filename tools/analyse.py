"""Bestandsaufnahme vor dem Linken: Wo liegen die fehlenden Symbole, welche festen DS-Adressen nutzt der Code?"""
import re, sys
from collections import Counter, defaultdict
from pathlib import Path

root = Path(__file__).resolve().parents[2]
decomp = root / "khdays-decomp"
port = root / "port3ds"

syms = defaultdict(list)
modules = [("main", decomp / "config/arm9/symbols.txt")]
modules += [(p.parent.name, p) for p in sorted((decomp / "config/arm9").glob("*/symbols.txt"))]
modules += [(p.parent.name, p) for p in sorted((decomp / "config/arm9/overlays").glob("*/symbols.txt"))]
for mod, path in modules:
    for line in path.read_text(encoding="utf-8").splitlines():
        m = re.match(r"(\S+)\s+kind:(\S+)\s+addr:(0x[0-9a-fA-F]+)", line)
        if m:
            syms[m[1]].append((mod, m[2], int(m[3], 16)))
print("Symbole:", len(syms), "Module:", len(modules))
undef = [l.split()[1] for l in (port / "undef.txt").read_text().splitlines()]
kinds, missing = Counter(), []
for n in undef:
    if n in syms:
        mod, kind, _ = syms[n][0]
        kinds[re.sub(r"\(.*", "", kind)] += 1
    else:
        missing.append(n)
print("fehlende Namen nach Art:", dict(kinds))
print("nicht in symbols.txt:", " ".join(missing))
print("Beispiel bss:", [(n, syms[n][0]) for n in undef if n in syms and "bss" in syms[n][0][1]][:4])
dups = [l.split()[1] for l in (port / "dups.txt").read_text().splitlines()]
print("doppelte:", " ".join(f"{n}:{syms[n][0][1] if n in syms else '-'}" for n in dups))

strip = re.compile(r"/\*.*?\*/|//[^\n]*", re.S)
lit = re.compile(r"\b0x0*([2-7][0-9a-fA-F]{6})\b")
regions, files, examples = Counter(), defaultdict(set), Counter()
excluded = set((port / "excluded.txt").read_text(encoding="utf-8").splitlines())
for base in ("src", "libs", "include"):
    for p in (decomp / base).rglob("*"):
        rel = p.relative_to(decomp).as_posix()
        if p.suffix not in (".c", ".h", ".cpp") or rel in excluded:
            continue
        for h in lit.findall(strip.sub("", p.read_text(encoding="utf-8", errors="replace"))):
            v = int(h, 16)
            r = f"0{v >> 24:x}xxxxxx"
            regions[r] += 1
            files[r].add(rel)
            if v >> 24 == 2:
                examples[f"0x0{v:x}"] += 1
for r in sorted(regions):
    print(r, regions[r], "Stellen in", len(files[r]), "Dateien")
print("02er Adressen:", examples.most_common(45))
