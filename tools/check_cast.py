"""Prueft die Zuordnung der KH2-Gelenke: wie weit wird jedes Gelenk in Ruhe gedreht?  python tools/check_cast.py <.../kh2/graphics>"""
import math, pickle, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import skel  # noqa: E402
root = Path(sys.argv[1]); days = pickle.loads((Path(__file__).resolve().parents[1] / "build/nodes.pkl").read_bytes())
seen = {}
for f in sorted(root.rglob("*.bones.txt")):
    name = f.name[:-10]; path = f.parent.parent.relative_to(root).as_posix(); key = (path, name)
    if key not in days or not (f.parent / (name + ".mdlx")).exists(): continue
    nodes = days[key][0]; have = {n: i for i, (n, _, _) in enumerate(nodes)}
    at = skel.kh2_bones((f.parent / (name + ".mdlx")).read_bytes())
    pairs = {int(w[0][4:]): w[1] for w in (z.split() for z in f.read_text(encoding="utf-8").splitlines()) if len(w) == 2 and w[0].startswith("kh2_")}
    out = []
    for b, n in pairs.items():
        kids = [c for c, m in pairs.items() if m in have and nodes[have[m]][1] == have.get(n)]
        if len(kids) != 1 or n not in have: continue
        a = [x - y for x, y in zip(at[kids[0]][1], at[b][1])]; g = [x - y for x, y in zip(nodes[have[pairs[kids[0]]]][2], nodes[have[n]][2])]
        la, lg = math.dist(a, (0, 0, 0)), math.dist(g, (0, 0, 0))
        if la < 1e-4 or lg < 1e-5: continue
        d = math.degrees(math.acos(max(-1, min(1, sum(x * y for x, y in zip(a, g)) / la / lg))))
        if d > 25: out.append(f"{b}->{n} {d:.0f} Grad (KH2 {[round(x, 1) for x in a]}, Days {[round(x * 100, 1) for x in g]})")
    seen.setdefault((f.read_text(encoding="utf-8").split(" als ")[0], tuple(out)), []).append(name)
for (m, out), names in seen.items(): print(m, names, *(out or ["in Ordnung"]), sep="\n    ")
