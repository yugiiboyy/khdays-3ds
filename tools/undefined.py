"""Welche Namen der bisher uebersetzten Dateien niemand definiert und welche mehrfach vorkommen (ein nm-Lauf je Paket)."""
import collections, concurrent.futures, pathlib, subprocess
root = pathlib.Path(__file__).resolve().parents[1]
nm = "C:/devkitPro/devkitARM/bin/arm-none-eabi-nm.exe"
objs = [p.relative_to(root).as_posix() for d in ("build/game", "build/rt") for p in (root / d).rglob("*.o")]
defined, used = collections.defaultdict(set), collections.defaultdict(set)
for line in (root / "build/gen/symbols.ld").read_text().splitlines():
    if " = " in line:
        defined[line.split(" = ")[0]].add("symbols.ld")
def run(i, part):
    rsp = root / f"build/tmp/nm{i}.rsp"
    rsp.write_text("\n".join(part))
    return subprocess.run([nm, "-A", "@" + rsp.as_posix()], cwd=root, capture_output=True, text=True).stdout
parts = [objs[i:i + 1500] for i in range(0, len(objs), 1500)]
with concurrent.futures.ThreadPoolExecutor(4) as pool:
    for text in pool.map(run, range(len(parts)), parts):
        for line in text.splitlines():
            f, rest = line.split(":", 1)
            w = rest.split()
            if w[-2] == "U":
                used[w[-1]].add(f)
            elif w[-2] in "TDBRC":
                defined[w[-1]].add(f)
libs = set()
for lib in ("C:/devkitPro/libctru/lib/libctru.a", "C:/devkitPro/devkitARM/arm-none-eabi/lib/armv6k/fpu/libc.a", "C:/devkitPro/devkitARM/arm-none-eabi/lib/armv6k/fpu/libm.a"):
    libs |= {l.split()[-1] for l in subprocess.run([nm, lib], capture_output=True, text=True).stdout.splitlines() if len(l.split()) == 3 and l.split()[1] in "TWDBRV"}
miss = {n: f for n, f in used.items() if n not in defined and n not in libs and not n.startswith("__aeabi")}
allsrc = {pathlib.Path(p).stem for p in (root / "build/gen/sources.mk").read_text().split() if p.endswith(".c")}
print(len(objs), "Objekte;", len(miss), "offen, davon ohne gleichnamige Quelldatei:")
for n in sorted(miss):
    if n not in allsrc:
        print("  ", n, len(miss[n]), sorted(miss[n])[0])
dup = {n: f for n, f in defined.items() if len(f) > 1}
print("mehrfach:", len(dup))
for n, f in sorted(dup.items()):
    print("  ", n, sorted(f)[:3])
clash = [n for n in defined if n in libs and defined[n] != {"symbols.ld"}]
print("auch in den Bibliotheken:", " ".join(sorted(clash)))
