"""Vergleicht die extern-Deklarationen von khdays_* im Spielcode mit den Definitionen in source/ und build/port."""
import collections, os, re
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SAME = {"unsigned": "u32", "unsigned int": "u32", "uint32_t": "u32", "KhdaysRef": "u32", "int": "s32", "int32_t": "s32", "signed int": "s32", "s32": "s32", "u32": "u32", "long": "s32", "unsigned long": "u32", "khdays_uptr": "u32", "size_t": "u32", "BOOL": "s32", "double": "f64", "float": "f32", "void": "void", "fx32": "s32"}
def kind(p):
    p = re.sub(r"\b(const|volatile|extern|static|inline)\b", " ", p).strip()
    if p in ("", "void"): return "void"
    if "*" in p or "[" in p: return "w"
    if p == "...": return "..."
    p = " ".join(p.split())
    for c in (p, " ".join(p.split()[:-1])):
        if c in SAME: return {"u32": "w", "s32": "w"}.get(SAME[c], SAME[c])
    if re.match(r"(unsigned )?(char|short)|[us](8|16)\b", p): return "small"
    if re.match(r"(unsigned )?long long|u?int64_t|[us]64", p): return "d"
    return "w?" + p
def sig(ret, args):
    depth, parts, cur = 0, [], ""
    for ch in args:
        depth += (ch == "(") - (ch == ")")
        if ch == "," and depth == 0: parts.append(cur); cur = ""
        else: cur += ch
    parts.append(cur)
    k = [kind(x) for x in parts]
    r = kind(ret + (" " if "*" in ret else ""))
    return (r, tuple(k if k != ["void"] else []))
RX = re.compile(r"(?m)^[ \t{]*((?:extern\s+)?(?:const\s+)?[A-Za-z_][\w ]*?[\s\*]+)(khdays_\w+|kh_\w+)\s*\(((?:[^()]|\([^()]*\))*)\)\s*([;{])")
calls, defs = collections.defaultdict(set), {}
for d in ("build/gen/src", "build/gen/include"):
    for folder, _, files in os.walk(os.path.join(root, d)):
        for f in files:
            with open(os.path.join(folder, f), encoding="utf-8", errors="replace") as h: text = h.read()
            if "khdays_" in text:
                for m in RX.finditer(text):
                    if m[4] == ";" and not re.match(r"\s*(return|else)\b", m[1]): calls[m[2]].add((sig(m[1], m[3]), f))
for d in ("source", "build/port"):
    for folder, _, files in os.walk(os.path.join(root, d)):
        for f in files:
            if f.endswith(".c"):
                with open(os.path.join(folder, f), encoding="utf-8", errors="replace") as h: text = h.read()
                for m in RX.finditer(text):
                    if m[4] == "{": defs[m[2]] = (sig(m[1], m[3]), f)
bad = 0
for n, uses in sorted(calls.items()):
    if n not in defs: continue
    for s in sorted({u[0] for u in uses}, key=str):
        d = defs[n][0]
        if s[1] != d[1] or (s[0] != d[0] and s[0] != "void"):
            bad += 1; print(n, "Aufruf", s, "Definition", d, [u[1] for u in uses if u[0] == s][:2])
print(len(calls), "aufgerufen,", sum(n in defs for n in calls), "hier definiert,", bad, "Abweichungen; ohne Definition:", " ".join(sorted(set(calls) - set(defs))))
