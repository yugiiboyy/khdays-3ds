"""Banner mit KH2-Roxas: python tools/banner3d.py <ebenen.pkl> <roxas-ordner> <stellung.bin> <ton.pcm (32000 Hz, 2 Kanaele)> <ziel.bnr> [vorschau]
Knochen "world": Roxas mit beiden Schluesselschwertern (starr, das HOME-Menue dreht das Modell); Knochen "name": Dornen, Herz und
Schriftzug (Billboard um die Hochachse, bleiben zum Betrachter gewandt). Eine Textur 512x512 ETC1A4 (tex3ds), 16-Bit-Dreiecke.
Aufbau aus der Vorlage symbol/vorlage.cgfx, Felder nach SPICA/Ohana3DS; keine Animation und keine weichen Gewichte (friert das echte Menue ein)."""
import math, os, pickle, struct, subprocess, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import banner as flat
import banner_model as bm

T = 512
FF, TEX = os.environ["FF"], "C:/devkitPro/tools/bin/tex3ds.exe"
PLACE = {"logo": (2, 2, 336, 121), "heart": (344, 2, 162, 168), 5: (0, 128, 188, 188), 6: (192, 128, 148, 148), 7: (344, 176, 148, 140),
         9: (0, 320, 200, 92), 11: (0, 416, 200, 92), "left": (204, 320, 150, 190), "right": (358, 320, 150, 190)}
SAME = {8: 5, 10: 9, 12: 11}  # dieselbe Textur mit weicher statt harter Deckung
THORNS = {"left": [(230.0, 105.0), (243.3, 105.0), (254.0, 121.7), (252.7, 146.7), (240.7, 165.0), (239.0, 202.7), (211.7, 203.3), (210.0, 244.0), (176.7, 238.3), (174.7, 297.3), (141.7, 318.3), (125.0, 350.0), (146.0, 366.0), (146.0, 376.7), (127.3, 389.3), (116.0, 410.0), (113.3, 443.3), (114.0, 462.7), (80.0, 480.7), (50.0, 423.3), (50.0, 371.7), (93.3, 371.7), (65.0, 343.3), (65.0, 323.3), (90.0, 276.7), (138.3, 233.3), (138.3, 218.3), (176.7, 220.0), (178.3, 171.7), (206.7, 163.3), (206.7, 146.7), (230.0, 140.0)],
          "right": [(413.3, 127.3), (520.0, 131.7), (540.0, 125.0), (538.3, 156.7), (536.7, 196.7), (590.0, 192.7), (560.0, 245.0), (601.7, 306.7), (657.3, 361.7), (615.0, 362.7), (616.7, 400.0), (654.0, 397.3), (654.0, 480.7), (631.7, 480.7), (625.0, 448.3), (593.3, 469.3), (576.7, 469.3), (578.7, 400.0), (600.0, 356.7), (602.0, 346.0), (568.3, 316.0), (569.3, 306.7), (553.3, 266.7), (521.7, 256.7), (522.7, 323.3), (559.3, 380.0), (556.0, 389.0), (506.7, 337.3), (502.3, 320.0), (505.0, 216.7), (514.0, 216.7), (515.0, 246.0), (539.3, 242.7), (546.7, 223.3), (483.3, 194.0), (483.3, 186.0), (519.3, 179.3), (520.7, 151.7), (475.0, 162.7), (466.7, 182.7), (446.7, 158.3)]}
SHARP = 0.35


def sharpen(px, w, h):
    out = []
    for y in range(h):
        for x in range(w):
            p = px[y * w + x]
            n = [px[j * w + i] for i, j in ((max(0, x - 1), y), (min(w - 1, x + 1), y), (x, max(0, y - 1)), (x, min(h - 1, y + 1)))]
            n = [q if q[3] > 40 else p for q in n]
            out.append(tuple(max(0, min(255, p[c] + SHARP * (p[c] - sum(q[c] for q in n) / 4))) for c in range(3)) + (p[3],))
    return out


def resize(d, w, h, tw, th):
    col = [tuple(d[i:i + 3]) for i in range(0, len(d), 4)]; a = [d[i + 3] / 255 for i in range(0, len(d), 4)]
    return flat.shrink(flat.bleed(col, a, w, h, 3), a, w, (0, 0, w, h), tw, th)


def baked(px, w, h, parts):
    """Himmelslicht (oben heller, unten dunkler) in die Textur: haengt nicht von der Drehung ab"""
    s, n = [0.0] * (w * h), [0] * (w * h)
    for v, idx in parts:
        for t in range(0, len(idx), 3):
            A, B, C = (v[i] for i in idx[t:t + 3]); P = [(q[6] * w, q[7] * h) for q in (A, B, C)]
            area = (P[1][0] - P[0][0]) * (P[2][1] - P[0][1]) - (P[2][0] - P[0][0]) * (P[1][1] - P[0][1])
            if abs(area) < 1e-6: continue
            for y in range(max(0, int(min(p[1] for p in P)) - 1), min(h, int(max(p[1] for p in P)) + 2)):
                for x in range(max(0, int(min(p[0] for p in P)) - 1), min(w, int(max(p[0] for p in P)) + 2)):
                    X, Y = x + .5, y + .5
                    a = ((P[1][0] - X) * (P[2][1] - Y) - (P[2][0] - X) * (P[1][1] - Y)) / area; b = ((P[2][0] - X) * (P[0][1] - Y) - (P[0][0] - X) * (P[2][1] - Y)) / area
                    if a < -.15 or b < -.15 or a + b > 1.15: continue
                    s[y * w + x] += a * A[4] + b * B[4] + (1 - a - b) * C[4]; n[y * w + x] += 1
    out = []
    for i, p in enumerate(px):
        k = 1 + 0.26 * max(-1, min(1, s[i] / n[i])) if n[i] else 1
        out.append(tuple(min(255, GAIN * k * 255 * (c / 255) ** GAMMA) for c in p[:3]) + (p[3],))
    return out


GAIN, GAMMA = 1.12, 0.9


def scene(layers, folder, pose):
    w, h, (fig, heart, logo) = pickle.load(open(layers, "rb"))
    atlas = [(0, 0, 0, 0)] * (T * T)

    def put(px, x, y, pw, ph):
        """mit einem Rand von 2 Punkten, damit nichts vom Nachbarn hereinlaeuft"""
        for j in range(-2, ph + 2):
            for i in range(-2, pw + 2):
                if 0 <= x + i < T and 0 <= y + j < T: atlas[(y + j) * T + x + i] = px[max(0, min(ph - 1, j)) * pw + max(0, min(pw - 1, i))]
    # feste Bilder: (Ebene, Kasten im Bild, Mitte x, Mitte y, Breite in Einheiten, Tiefe, Lagen, Dicke)
    still, k = [], 1170 / 700
    masks = {}
    for name, poly in THORNS.items():
        q = [(x * k, y * k) for x, y in poly]
        a = [fig[1][i] if fig[1][i] > 0 and flat.inside(q, i % w, i // w) else 0.0 for i in range(w * h)]
        masks[name] = (fig[0], a)
    masks["heart"], masks["logo"] = heart, logo
    KB, KL = 15.6 / 700, 18.6 / 1141  # Einheiten je Bildpunkt: Dornen, Schriftzug (samt Herz)
    for name, z, steps, thick in (("left", -7.6, 1, 0), ("right", -7.6, 1, 0), ("heart", 4.9, 3, .4), ("logo", 6.0, 5, .7)):
        col, a = masks[name]; b = flat.box(a, w, h); x, y, pw, ph = PLACE[name]
        px = sharpen(flat.shrink(flat.bleed(col, a, w, h, 5), a, w, b, pw, ph), pw, ph); put(px, x, y, pw, ph)
        for s in range(steps):
            Z = z + (thick * s / (steps - 1) if steps > 1 else 0)
            kk = KB if name in THORNS else KL * (0.76 if name == "heart" else 1)
            X = lambda p: (p - w / 2) * kk
            Y = (lambda p: 12.0 - (p - 180) * kk) if name in THORNS else (lambda p: -3.95 - (p - 895) * kk)
            for (px_, py_), (u, v) in zip(((b[0], b[3]), (b[2], b[3]), (b[0], b[1]), (b[2], b[1])), ((0, ph), (pw, ph), (0, 0), (pw, 0))):
                still.append((X(px_), Y(py_), Z, (x + u) / T, 1 - (y + v) / T))
    si = [q for n in range(len(still) // 4) for q in (4 * n, 4 * n + 1, 4 * n + 2, 4 * n + 1, 4 * n + 3, 4 * n + 2)]
    # Roxas
    tx, ms = bm.textures(folder), bm.posed(pose, math.radians(TURN))
    for t in (5, 6, 7, 9, 11):
        x, y, pw, ph = PLACE[t]; _, tw, th, d = tx[t]
        use = [(v, i) for _, n, _, v, i in ms if SAME.get(n, n) == t]
        put(sharpen(baked(resize(d, tw, th, pw, ph), pw, ph, use), pw, ph), x, y, pw, ph)
    verts, idx = [], []
    for _, n, two, v, i in ms:
        x, y, pw, ph = PLACE[SAME.get(n, n)]; base = len(verts)
        verts += [(p[0] * TALL, LOW + p[1] * TALL, p[2] * TALL, (x + p[6] * pw) / T, 1 - (y + p[7] * ph) / T) for p in v]
        for q in range(0, len(i), 3):
            a, b, c = i[q:q + 3]
            if len({a, b, c}) < 3: continue
            idx += [base + a, base + c, base + b] if FLIP else [base + a, base + b, base + c]
            if two: idx += [base + a, base + b, base + c] if FLIP else [base + a, base + c, base + b]
    return atlas, (verts, idx), (still, si)


TURN, TALL, LOW, FLIP = 0, 12.5, -2.7, False


def tex3ds(atlas, stem):
    raw = bytes(max(0, min(255, int(c + .5))) for p in atlas for c in p)
    bm.png(raw, T, T, stem + ".png", "rgba")
    subprocess.run([TEX, "-r", "-z", "none", "-q", "high", "-f", "etc1a4", "-o", stem + ".etc", "-p", stem + "_echt.png", stem + ".png"], check=True)
    d = Path(stem + ".etc").read_bytes()[4:]; assert len(d) == T * T, len(d)
    return d


def tree(names):
    """Patricia-Baum der DICT-Bloecke: [(Bit, links, rechts)], Eintrag 0 ist die Wurzel"""
    bit = lambda s, b: s is not None and (b >> 3) < len(s) and ord(s[b >> 3]) >> (b & 7) & 1 == 1
    N = [[0xFFFFFFFF, 0, 0, None]]

    def walk(name, stop=0):
        root = N[0]; o = root[1]; left = N[o]
        while root[0] > left[0] > stop:
            o = left[2] if bit(name, left[0]) else left[1]; root, left = left, N[o]
        return o, root
    top = max(map(len, names)) * 8 - 1
    for s in names:
        b, (i, _) = top, walk(s)
        while bit(N[i][3], b) == bit(s, b): b -= 1; assert b >= 0
        o, root = walk(s, b)
        N.append([b, o, len(N), s] if bit(s, b) else [b, len(N), o, s])
        if bit(s, root[0]): root[2] = len(N) - 1
        else: root[1] = len(N) - 1
    return [tuple(n[:3]) for n in N]


def cgfx(template, tex, moving, still):
    t = Path(template).read_bytes(); g = bytearray(t[:0x14F8])
    r = lambda o: struct.unpack_from("<I", g, o)[0]
    put = lambda o, *v: struct.pack_into(f"<{len(v)}I", g, o, *(x & 0xFFFFFFFF for x in v))
    ptr = lambda at, to: put(at, to - at)
    assert t[0x14F8:0x14FC] == b"IMAG" and r(0x1A0) == 1 and r(0x1CC) + 0x1CC == 0xED4 and r(0xEEC) == 1 and struct.unpack_from("<I", g, 0x1000)[0] == 5
    # der Baum muss die Baeume der Vorlage genau nachbilden
    for at in (0xC0, 0x1D8, 0x3C8, 0xF00):
        n = r(at + 8); names = []
        for i in range(1, n + 1):
            s = at + 12 + 16 * i + 8; s += r(s); names.append(g[s:g.index(0, s)].decode())
        assert tree(names) == [(r(at + 12 + 16 * i), r(at + 16 + 16 * i) & 0xFFFF, r(at + 16 + 16 * i) >> 16) for i in range(n + 1)], names

    def new(data):
        while len(g) % 4: g.append(0)
        at = len(g); g.extend(data); return at

    def dic(names, strings, targets):
        at = new(b"DICT" + struct.pack("<2I", 12 + 16 * (len(names) + 1), len(names)) + b"".join(struct.pack("<I2H2I", b, l, r_, 0, 0) for b, l, r_ in tree(names)))
        for i, (s, q) in enumerate(zip(strings, targets), 1): ptr(at + 12 + 16 * i + 8, s); ptr(at + 12 + 16 * i + 12, q)
        return at
    names = ["COMMON_ROOT", "world", "name"]
    strings = [new(n.encode() + b"\0") for n in names]
    # Knochen
    one = struct.pack("<12f", 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0)
    bones = [new(struct.pack("<8I", 0, 0x1DF, i, 0xFFFFFFFF if i == 0 else 0, 0, 0, 0, 0) + struct.pack("<9f", 1, 1, 1, 0, 0, 0, 0, 0, 0) + one * 3 + struct.pack("<3I", 5 if i == 2 else 0, 0, 0)) for i in range(3)]
    assert bones[1] - bones[0] == 0xF00 + 0x10C - 0xF2C + 0  # so lang wie der Knochen der Vorlage
    for b, s in zip(bones, strings): ptr(b, s)
    ptr(bones[1] + 16, bones[0]); ptr(bones[2] + 16, bones[0]); ptr(bones[0] + 20, bones[1]); ptr(bones[2] + 24, bones[1]); ptr(bones[1] + 28, bones[2])
    put(0xEEC, 3); ptr(0xEF0, dic(names, strings, bones)); ptr(0xEF4, bones[0])
    # Gruppe SkeletalAnimation: je Knochen ein Glied nach dem Muster der Vorlage
    assert r(0x260) == 1 and r(0x2A4) == 0x40000000
    glied = []
    for s in strings:
        m = new(bytes(g[0x2A4:0x2D4])); glied.append(m)
        for o in (4, 8, 0x28): ptr(m + o, s)
    put(0x260, 3); ptr(0x264, dic(names, strings, glied))
    # Netze und Formen
    empty, meshes, shapes, late = 0x14A4, [], [], []
    for n, (verts, idx) in enumerate((moving, still)):
        m = new(bytes(g[0x838:0x8B8])); meshes.append(m)
        ptr(m + 0xC, strings[n + 1]); put(m + 0x18, n, 0); ptr(m + 0x20, 0xEC); g[m + 0x25] = n; ptr(m + 0x70, strings[n + 1])
        f = new(bytes(g[0xD48:0xED4])); shapes.append(f); at = lambda o: f + o - 0xD48
        ptr(at(0xD54), empty)
        lo, hi = ([q(v[c] for v in verts) for c in range(3)] for q in (min, max))
        struct.pack_into("<3f", g, at(0xD98), *((a + b) / 2 for a, b in zip(lo, hi))); struct.pack_into("<3f", g, at(0xDC8), *(b - a for a, b in zip(lo, hi)))
        put(at(0xDE8), n + 1)  # der Knochen; Verformung bleibt 0 (starr)
        # Flaechen mit eigenem Platz fuer die zwei Felder, die das Menue beim Laden beschreibt
        face = new(struct.pack("<6I", 1, 0, 1, 0, 0, 0) + bytes(8) + bytes(g[0xE08:0xE34]))
        ptr(at(0xDEC), face); ptr(face + 4, face + 24); ptr(face + 12, face + 28); ptr(face + 24, face + 32)
        d = face + 32; put(d, 0x1403)
        late.append((d + 8, struct.pack(f"<{len(idx)}H", *idx))); late.append((at(0xE48), b"".join(struct.pack("<5f", *v) for v in verts)))
        assert max(idx) < len(verts) < 65536
    a = new(bytes(16)); put(0x1A0, 2); ptr(0x1A4, a); put(0x1B0, 2); ptr(0x1B4, a + 8)
    for i in (0, 1): ptr(a + 4 * i, meshes[i]); ptr(a + 8 + 4 * i, shapes[i])
    # Material: Tiefe pruefen und schreiben, durchsichtige Punkte verwerfen
    assert (r(0x9D0), r(0x9D8), r(0xD10), r(0xD14)) == (1, 0x10107, 0x10, 0xF0104)
    put(0x9D0, 3); put(0xD10, 1 | 6 << 4 | 0x30 << 8)
    # Textur
    put(0x1024, T, T, 0x675B, 0); put(0x1040, 13); put(0x1048, T, T, len(tex)); put(0x105C, 8)
    late.append((0x1050, tex))
    while (len(g) + 8) % 128: g.append(0)
    put(0x18, len(g) - 0x14); image = len(g); g += b"IMAG" + bytes(4)
    for field, data in late:
        while len(g) % (128 if field == 0x1050 else 16): g.append(0)
        put(field, len(data)); ptr(field + 4, len(g)); g += data
    while len(g) % 128: g.append(0)
    put(image + 4, len(g) - image); put(0xC, len(g))
    return bytes(g)


def check(g):
    """liest die fertige Datei unabhaengig nach den Formatbeschreibungen und liefert Netze je Knochen"""
    r = lambda o: struct.unpack_from("<I", g, o)[0]
    p = lambda o: o + struct.unpack_from("<i", g, o)[0] if r(o) else 0
    s = lambda o: g[p(o):g.index(0, p(o))].decode()

    def dic(o):
        n, d = r(o), p(o + 4)
        if not n: return {}
        assert g[d:d + 4] == b"DICT" and r(d + 8) == n and r(d + 4) == 12 + 16 * (n + 1)
        out = {}
        for i in range(1, n + 1): out[s(d + 12 + 16 * i + 8)] = p(d + 12 + 16 * i + 12)
        for name in out:  # Suche wie im Programm
            at = lambda i: d + 12 + 16 * i
            up, i = 0, r(at(0) + 4) & 0xFFFF
            while r(at(up)) > r(at(i)):
                b = r(at(i)); up, c = i, name.encode().ljust(64, b"\0"); i = r(at(i) + 4) >> (16 if c[b >> 3] >> (b & 7) & 1 else 0) & 0xFFFF
            assert s(at(i) + 8) == name, name
        return out
    assert g[:4] == b"CGFX" and r(0xC) == len(g) <= 0x80000 and r(0x10) == 2 and g[0x14:0x18] == b"DATA"
    im = 0x14 + r(0x18); assert g[im:im + 4] == b"IMAG" and im + r(im + 4) == len(g)
    models, tex = dic(0x1C), dic(0x24); assert list(models) == ["COMMON"] and not dic(0x1C + 72)
    m = models["COMMON"]; assert r(m) == 0x40000092 and g[m + 4:m + 8] == b"CMDL"
    sk = p(m + 0xE0); assert r(sk) == 0x2000000; bones = dic(sk + 0x18); order = {}
    for n, b in bones.items():
        assert s(b) == n; order[r(b + 8)] = n
        up = p(b + 16); assert (r(b + 12) == 0xFFFFFFFF and up == 0) or r(up + 8) == r(b + 12)
        assert r(b + 0x20 + 36 + 144) == (5 if n == "name" else 0)
    assert p(sk + 0x20) == bones[order[0]]
    groups = dic(m + 0x28); assert set(dic(groups["SkeletalAnimation"] + 0x10)) == set(bones)
    out = {}
    for i in range(r(m + 0xB4)):
        q = p(p(m + 0xB8) + 4 * i); assert r(q) == 0x1000000 and p(q + 0x20) == m
        f = p(p(m + 0xC8) + 4 * r(q + 0x18)); assert r(f) == 0x10000001 and r(f + 0x2C) == 1
        sub = p(p(f + 0x30)); assert r(sub) == 1 and r(sub + 8) == 0; bone = order[r(p(sub + 4))]; assert s(q + 0x70) == bone
        face = p(p(sub + 16)); d = p(p(face + 4)); assert r(d) == 0x1403
        ib = p(d + 12); idx = struct.unpack_from(f"<{r(d + 8) // 2}H", g, ib)
        vb = p(p(f + 0x3C)); assert r(vb) == 0x40000002 and r(vb + 0x24) == 20 and r(vb + 0x28) == 2
        use = [(r(p(p(vb + 0x2C) + 4 * k) + 4), r(p(p(vb + 0x2C) + 4 * k) + 0x24), r(p(p(vb + 0x2C) + 4 * k) + 0x28), r(p(p(vb + 0x2C) + 4 * k) + 0x30)) for k in (0, 1)]
        assert use == [(0, 0x1406, 3, 0), (4, 0x1406, 2, 12)], use
        v = [struct.unpack_from("<5f", g, p(vb + 0x18) + 20 * k) for k in range(r(vb + 0x14) // 20)]; assert max(idx) < len(v) and ib > im
        out[bone] = (v, idx)
    x = tex["COMMON1"]; assert (r(x + 0x18), r(x + 0x1C), r(x + 0x34), r(x + 0x44)) == (T, T, 13, T * T) and p(x + 0x48) + T * T <= len(g) and p(x + 0x48) % 128 == 0
    return out


def show(args):
    """so sieht es die Kamera des HOME-Menues: 30 Grad, Standort (0, 1, 44.786)"""
    parts, tex, angle, W, H = args
    px = [(216 + 30 * y // H, 224 + 24 * y // H, 236 + 14 * y // H) for y in range(H) for _ in range(W)]; dep = [1e9] * (W * H)
    f = H / 2 / math.tan(math.radians(15)); ca, sa = math.cos(angle), math.sin(angle)
    for bone in ("world", "name"):
        v, idx = parts[bone]; P = []
        for x, y, z, u, w in v:
            if bone == "world": x, z = x * ca + z * sa, z * ca - x * sa
            d = 44.786 - z; P.append((W / 2 + x * f / d, H / 2 - (y - 1) * f / d, 1 / d, u / d, w / d))
        for t in range(0, len(idx), 3):
            (ax, ay, az, au, av), (bx, by, bz, bu, bv), (cx, cy, cz, cu, cv) = (P[i] for i in idx[t:t + 3])
            area = (bx - ax) * (cy - ay) - (cx - ax) * (by - ay)
            if area > -1e-9: continue  # Rueckseite
            for y in range(max(0, math.ceil(min(ay, by, cy) - .5)), min(H, math.ceil(max(ay, by, cy) - .5))):
                for x in range(max(0, math.ceil(min(ax, bx, cx) - .5)), min(W, math.ceil(max(ax, bx, cx) - .5))):
                    X, Y = x + .5, y + .5
                    a = ((bx - X) * (cy - Y) - (cx - X) * (by - Y)) / area; b = ((cx - X) * (ay - Y) - (ax - X) * (cy - Y)) / area; c = 1 - a - b
                    if a < 0 or b < 0 or c < 0: continue
                    q = a * az + b * bz + c * cz; o = y * W + x
                    if 1 / q >= dep[o]: continue
                    U, V = (a * au + b * bu + c * cu) / q * T - .5, (1 - (a * av + b * bv + c * cv) / q) * T - .5
                    ix, iy = math.floor(U), math.floor(V); fx, fy = U - ix, V - iy; s = [0.0] * 4
                    for dx, dy, k in ((0, 0, (1 - fx) * (1 - fy)), (1, 0, fx * (1 - fy)), (0, 1, (1 - fx) * fy), (1, 1, fx * fy)):
                        j = ((iy + dy) % T * T + (ix + dx) % T) * 4
                        for e in range(4): s[e] += k * tex[j + e]
                    if s[3] <= 0x30: continue
                    al = s[3] / 255; dep[o] = 1 / q; px[o] = tuple(px[o][e] * (1 - al) + s[e] * al for e in range(3))
    return bytes(int(max(0, min(255, c))) for p in px for c in p)


if __name__ == "__main__":
    layers, folder, pose, sound, target = sys.argv[1:6]
    atlas, moving, still = scene(layers, folder, pose)
    stem = os.environ.get("ZWISCHEN", "build/banner/atlas"); tex = tex3ds(atlas, stem)
    g = cgfx("symbol/vorlage.cgfx", tex, moving, still); parts = check(g)
    print(len(moving[0]), "Ecken", len(moving[1]) // 3, "Dreiecke Roxas,", len(still[1]) // 3, "fest, CGFX", len(g), "von", 0x80000)
    if len(sys.argv) > 6:
        from multiprocessing import Pool
        real = flat.raw(["-i", stem + "_echt.png"], "rgba"); n = int(os.environ.get("BILDER", 8))
        with Pool(8) as p: fr = p.map(show, [(parts, real, 2 * math.pi * i / n, 400, 240) for i in range(n)])
        Path(sys.argv[6] + ".rgb").write_bytes(b"".join(fr))
    if os.environ.get("NUR_BILD"): sys.exit()
    z = flat.lz11(g); assert flat.unlz11(z) == g; z += bytes(-(0x88 + len(z)) % 32)
    snd = flat.cwav(Path(sound).read_bytes(), 32000)
    Path(target).write_bytes(b"CBMD" + struct.pack("<2I", 0, 0x88) + bytes(0x84 - 12) + struct.pack("<I", 0x88 + len(z)) + z + snd)
    print("gepackt", len(z), "Ton", len(snd), "Banner", os.path.getsize(target))
