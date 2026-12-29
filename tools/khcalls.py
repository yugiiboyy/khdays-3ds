"""Welche khdays_-Funktionen der Spielcode ruft, die der Kern noch nicht hat, mit einer Deklaration dazu (ein Durchgang)."""
import re, pathlib
root = pathlib.Path(__file__).resolve().parents[1]
have = set((root / "build/obj/def.txt").read_text().split())
seen, decl = {}, {}
call = re.compile(r"\b(khdays_\w+)\s*\(")
for p in (root / "build/gen/src").rglob("*.c"):
    t = p.read_text(encoding="utf-8", errors="replace")
    if "khdays_" not in t:
        continue
    for m in call.finditer(t):
        n = m[1]
        if n in have or "ovcall" in n:
            continue
        seen[n] = seen.get(n, 0) + 1
        if n not in decl:
            d = re.search(r"extern[^;{}]*\b" + n + r"\s*\([^;]*\)\s*;", t)
            if d:
                decl[n] = " ".join(d[0].split())
for n in sorted(seen):
    print(f"{seen[n]:5} {decl.get(n, n)}")
