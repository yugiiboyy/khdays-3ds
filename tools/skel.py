"""Skelette der Days- und KH2-Modelle (nur lesend).  python tools/skel.py ds <nds> [Ordner] | kh2 <iso> <Modell>..."""
import math, struct, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "khdays-port" / "tools"))
import decompress_data as dd  # noqa: E402

fx = lambda v: v / 4096


def nds_files(d):
    fnt, _, fat, _ = struct.unpack_from("<4I", d, 0x40)

    def walk(i, pre):
        o, first, _ = struct.unpack_from("<IHH", d, fnt + 8 * (i & 0xFFF))
        p = fnt + o
        while d[p]:
            n, sub = d[p] & 0x7F, d[p] & 0x80
            s = d[p + 1:p + 1 + n].decode("latin1")
            p += 1 + n
            if sub:
                yield from walk(struct.unpack_from("<H", d, p)[0], pre + s + "/")
                p += 2
            else:
                a, b = struct.unpack_from("<II", d, fat + 8 * first)
                yield pre + s, d[a:b]
                first += 1
    return walk(0xF000, "")


def unz(b):
    return dd.decompress_nitro(b)[1] if b[:1] in (b"\x10", b"\x11") else b


def entries(name, b):
    """(Unterdatei oder "", Daten) wie in den Namen von --dump-graphics (<Datei>#<Nr>)"""
    if b[:2] != b"P2":
        return [("", unz(b))]
    count = struct.unpack_from("<H", b, 2)[0] & 0x7FFF
    start = struct.unpack_from("<I", b, 0xC)[0]
    sec = struct.unpack_from(f"<{count}H", b, 0x10)
    size = struct.unpack_from(f"<{count}I", b, 0x10 + (count + 1) // 2 * 4)
    out = []
    for i in range(count):
        at, n = sec[i] * 0x200 + start, size[i] & 0x7FFFFFFF
        if n:
            out.append((f"#{i}", dd.decompress_nitro(b[at:at + n])[1] if size[i] >> 31 else b[at:at + n]))
    return out


def names(b, o):
    count = b[o + 1]
    data = o + 8 + 4 * (count + 1)
    es = struct.unpack_from("<H", b, data)[0]
    at = data + 4 + count * es
    return [(b[at + 16 * i:at + 16 * i + 16].split(b"\0")[0].decode("latin1"),
             struct.unpack_from("<I", b, data + 4 + i * es)[0]) for i in range(count)]


def cross(a, b):
    return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]


def pivot(info, a, b):
    sel, neg = info & 0xF, info >> 4 & 0xF
    one, c, d = -1.0 if neg & 1 else 1.0, -b if neg & 2 else b, -a if neg & 4 else a
    m, vals = [[0.0] * 3 for _ in range(3)], [a, b, c, d]
    m[sel // 3][sel % 3] = one
    for r in range(3):
        for k in range(3):
            if r != sel // 3 and k != sel % 3:
                m[r][k] = vals.pop(0)
    return m


def ds_models(b):
    """[(Name, [(Knoten, Elternteil, Weltposition)], Dreieckzahl)] aller BMD0 in b; Zeilenvektoren"""
    out, base = [], b.find(b"BMD0")
    while base >= 0:
        blocks = struct.unpack_from("<H", b, base + 14)[0]
        for o in struct.unpack_from(f"<{blocks}I", b, base + 16) if blocks < 4 else ():
            block = base + o
            if b[block:block + 4] != b"MDL0":
                continue
            for name, at in names(b, block + 8):
                m = block + at
                scale = fx(struct.unpack_from("<i", b, m + 0x1C)[0])
                tris = struct.unpack_from("<H", b, m + 0x26)[0]
                local, label = [], []
                for nn, na in names(b, m + 0x40):
                    p = m + 0x40 + na
                    fl, m00 = struct.unpack_from("<Hh", b, p)
                    p += 4
                    t, r = [0.0] * 3, [[float(i == j) for j in range(3)] for i in range(3)]
                    if not fl & 1:
                        t = [fx(v) for v in struct.unpack_from("<3i", b, p)]
                        p += 12
                    if not fl & 2:
                        if fl & 8:
                            r = pivot(fl >> 4 & 0xFF, *map(fx, struct.unpack_from("<2h", b, p)))
                        else:
                            v = [fx(x) for x in (m00, *struct.unpack_from("<8h", b, p))]
                            r = [v[:3], v[3:6], v[6:]]
                    label.append(nn)
                    local.append((r, t))
                parents = ds_parents(b, m, len(label))
                world = {}

                def w(i):
                    if i not in world:
                        r, t = local[i]
                        if parents[i] >= 0:
                            R, T = w(parents[i])
                            r, t = [[sum(r[a][k] * R[k][c] for k in range(3)) for c in range(3)] for a in range(3)], \
                                [sum(t[k] * R[k][c] for k in range(3)) + T[c] for c in range(3)]
                        world[i] = r, t
                    return world[i]
                out.append((name, [(label[i], parents[i], [v * scale if False else v for v in w(i)[1]]) for i in range(len(label))],
                            tris, scale))
        base = b.find(b"BMD0", base + 4)
    return out


def ds_parents(b, model, count):
    p, end = (model + struct.unpack_from("<I", b, model + k)[0] for k in (4, 8))
    parents, extra = [-1] * count, (0, 1, 1, 2)
    while p < end:
        op, v = b[p] & 0x1F, min(b[p] >> 5, 3)
        if op == 1:
            break
        if op == 6:
            if b[p + 1] != b[p + 2] and b[p + 1] < count:
                parents[b[p + 1]] = b[p + 2]
            p += 4 + extra[v]
        elif op in (7, 8):
            p += 2 + extra[v]
        elif op == 9:
            p += 3 + 3 * b[p + 2]
        elif op == 0xA:
            p += 9
        elif op in (2, 0xC, 0xD):
            p += 3
        elif op in (3, 4, 5):
            p += 2
        else:
            p += 1
    return parents


def kh2_bones(d):
    """[(Elternteil, Weltposition in cm)] eines .mdlx"""
    n = struct.unpack_from("<I", d, 4)[0]
    at = next(struct.unpack_from("<I", d, 24 + 16 * i)[0] for i in range(n)
              if struct.unpack_from("<H", d, 16 + 16 * i)[0] == 4) + 0x90
    count, table = struct.unpack_from("<H", d, at + 0x10)[0], struct.unpack_from("<I", d, at + 0x14)[0]
    world, out = [], []
    for i in range(count):
        v = struct.unpack_from("<4i12f", d, at + table + 64 * i)
        r = [[float(a == b) for b in range(3)] for a in range(3)]
        for ax, ang in enumerate(v[8:11]):
            c, s, j, k = math.cos(ang), math.sin(ang), (ax + 1) % 3, (ax + 2) % 3
            r[j], r[k] = [c * r[j][q] - s * r[k][q] for q in range(3)], [s * r[j][q] + c * r[k][q] for q in range(3)]
        t = list(v[12:15])
        if v[1] >= 0:
            R, T = world[v[1]]
            r, t = [[sum(R[a][q] * r[q][b] for q in range(3)) for b in range(3)] for a in range(3)], \
                [sum(R[a][q] * t[q] for q in range(3)) + T[a] for a in range(3)]
        world.append((r, t))
        out.append((v[1], t))
    return out


if __name__ == "__main__":
    if sys.argv[1] == "ds":
        for f, b in nds_files(Path(sys.argv[2]).read_bytes()):
            if not f.startswith(tuple(sys.argv[3:] or ["mi/ch/", "mi/mo/"])):
                continue
            for sub, e in entries(f, b):
                for name, nodes, tris, scale in ds_models(e):
                    ys = [n[2][1] for n in nodes]
                    print(f"{f}{sub} {name} Knoten {len(nodes)} Dreiecke {tris} Hoehe {max(ys) - min(ys):.2f} Bip {sum(n[0].startswith('Bip') for n in nodes)}")
    else:
        from kh2img import Kh2
        k = Kh2(sys.argv[2])
        for m in sys.argv[3:]:
            print(m)
            for i, (p, t) in enumerate(kh2_bones(k.get("obj/" + m + ".mdlx"))):
                print(i, "von", p, [round(x, 1) for x in t])
