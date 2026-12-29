"""Ordnet die Knochen eines KH2-Modells den Knoten einer Days-Figur zu (menschenaehnliche Skelette).
python tools/kh2_pairs.py <iso> <KH2-Modell>...   zeigt die gefundenen Gelenke; benutzt von kh2_pack.py"""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from skel import kh2_bones  # noqa: E402


def joints(mdlx):
    """{Gelenk: Knochennummer} aus Ruhehaltung (T) und Eltern; None, wenn es kein solches Skelett ist"""
    b = kh2_bones(mdlx)
    n = len(b)
    kids = [[] for _ in b]
    for i, (p, _) in enumerate(b):
        if p >= 0:
            kids[p].append(i)
    at = [t for _, t in b]
    under = [None] * n
    for i in reversed(range(n)):
        under[i] = [i] + [d for k in kids[i] for d in under[k]]

    def path(top, end):
        out = [end]
        while out[-1] != top:
            out.append(b[out[-1]][0])
        return out[::-1]

    def points(p):
        """Je Ort der letzte Knochen des Pfads, der dort liegt"""
        out = []
        for i in p:
            if out and sum((x - y) ** 2 for x, y in zip(at[i], at[out[-1]])) < 0.25:
                out[-1] = i
            else:
                out.append(i)
        return out

    height = max(t[1] for t in at)
    # Beine: je Seite der Teilbaum, der am tiefsten reicht
    low = {s: min((i for i in range(n) if s * at[i][0] > 0.02 * height and len(under[i]) >= 1),
                  key=lambda i: (round(at[i][1]), i), default=None) for s in (1, -1)}
    if None in low.values():
        return None
    up = {s: path(0, low[s]) for s in low}
    hips = [x for x, y in zip(up[1], up[-1]) if x == y][-1]
    r = {"root": 0, "hips": hips}
    for s, c in ((1, "L"), (-1, "R")):
        leg = points(path(hips, low[s])[1:])
        leg = [i for i in leg if s * at[i][0] > 0.01 * height]
        if len(leg) < 3:
            return None
        r[c + "thigh"], r[c + "calf"], r[c + "foot"] = leg[:3]
    # Arme: je Seite die Fingerspitze, der Zweigpunkt darueber ist die Brust
    legs = set(under[hips])
    tip = {}
    for s in (1, -1):
        side = [i for i in range(n) if i not in legs and s * at[i][0] > 0.12 * height and at[i][1] > 0.3 * height]
        if not side:
            return None
        # die Hand: der Knochen mit den meisten Abzweigen (Finger), weit aussen
        far = max(abs(at[i][0]) for i in side)
        tip[s] = max(side, key=lambda i: (abs(at[i][0]) > 0.45 * far) * (len({round(at[k][0] * 4) * 1000 + round(at[k][2] * 4) + round(at[k][1] * 4) / 1000 for k in kids[i]}) * 10 + len(under[i]) / n))
    pa, pb = path(0, tip[1]), path(0, tip[-1])
    chest = [x for x, y in zip(pa, pb) if x == y][-1]
    for s, c in ((1, "L"), (-1, "R")):
        arm = points(path(chest, tip[s])[1:])
        r[c + "arm"] = [(i, round(abs(at[i][0]), 1)) for i in arm]
    # Kopf: von der Brust gerade nach oben
    top = [i for i in under[chest] if abs(at[i][0]) < 0.02 * height and at[i][1] > at[chest][1]]
    if top:
        head = points(path(chest, max(top, key=lambda i: (len(under[i]) > 1, at[i][1])))[1:])
        r["neck"] = [(i, round(at[i][1], 1)) for i in head]
    r["spine"] = [(i, round(at[i][1], 1)) for i in points(path(0, chest))]
    return r


if __name__ == "__main__":
    from kh2img import Kh2
    k = Kh2(sys.argv[1])
    for m in sys.argv[2:]:
        print(m, joints(k.get("obj/" + m + ".mdlx")))
