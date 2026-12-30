"""3D-Banner fuer die CIA, nur aus den eigenen Spieldateien: python tools/banner_own.py <kh2.iso> <Mare.hed oder -> <ffmpeg oder -> <ziel.bnr> [vorschau]
mit <ziel.png> statt <ziel.bnr>: das Symbol, 48 x 48 (Roxas' Kopf)
Roxas und die Schluesselschwerter Oathkeeper und Oblivion kommen aus der KH2-ISO, der Schriftzug mit Herz aus dem Titelbild der PC-Fassung (ohne sie: art/banner.png).
Pose, Ranken und Akkord sind hier selbst gemacht, davor klingt ein Menueton aus der ISO. Das HOME-Menue dreht den Knochen "world" (Roxas), "name" bleibt zum Betrachter gewandt."""
import array, base64, math, os, struct, subprocess, sys, tempfile, zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
iso, mare, ffmpeg, target = sys.argv[1:5] if __name__ == "__main__" else [""] * 4
os.environ["FF"] = ffmpeg
import banner as flat  # noqa: E402
import banner3d as b3  # noqa: E402
import kh2view as kv  # noqa: E402
import plain_banner  # noqa: E402

T = b3.T
PLACE = {"logo": (2, 2, 330, 208), "r0": (336, 2, 172, 172), "r1": (2, 216, 200, 200), "w10": (206, 216, 200, 92), "w20": (206, 312, 200, 92), "bolt": (412, 180, 96, 230)}

# Drehungen in Grad um die Achsen der Grundhaltung (x: Roxas' Linke, y: oben, z: vorn), in dieser Reihenfolge; Kinder drehen mit
POSE = {
    1: (("y", 18),), 96: (("x", 8), ("y", -8)), 97: (("y", -6),), 165: (("x", -8), ("y", -8)),
    # Beine: breiter Stand, das linke vorn
    5: (("x", -20), ("z", 17)), 6: (("x", 24),), 9: (("x", -4), ("z", -12)), 14: (("x", 8), ("z", -26)), 15: (("x", 22),), 18: (("x", -26), ("z", 20)),
    103: (("x", 80),), 220: (("x", 80),),  # die Baender der Kapuze haengen
    # linker Arm vor dem Koerper nach unten, rechter erhoben
    111: (("z", -48), ("y", -30)), 112: (("y", -34),), 130: (("y", 50),),
    228: (("z", -2), ("y", -22)), 229: (("z", -56),), 247: (("x", 13), ("y", -30)),
    # der Mantel weicht den Beinen aus
    35: (("z", 15), ("x", -24)), 43: (("z", 27), ("x", -8)), 51: (("z", 14), ("x", 10)), 59: (("z", -12), ("x", 4)), 67: (("z", -33), ("x", 4)), 75: (("z", -27), ("x", 20)), 27: (("x", 16),), 83: (("x", -14),),
}
WEAPONS = {"w20": ("W_EX010_20", 250, ()), "w10": ("W_EX010_10", 133, ())}


def turn(axis, deg):
    c, s, j, k = math.cos(math.radians(deg)), math.sin(math.radians(deg)), (axis + 1) % 3, (axis + 2) % 3
    r = [[float(a == b) for b in range(3)] for a in range(3)]
    r[j][j], r[j][k], r[k][j], r[k][k] = c, -s, s, c
    return r


mul = lambda a, b: [[sum(a[i][q] * b[q][j] for q in range(3)) for j in range(3)] for i in range(3)]
app = lambda a, v: [sum(a[i][q] * v[q] for q in range(3)) for i in range(3)]


def spun(steps):
    r = turn(0, 0)
    for axis, deg in steps:
        r = mul(turn("xyz".index(axis), deg), r)
    return r


def pose(rest, parents):
    """Welthaltung jedes Knochens: (Drehung, Ort) und die Drehung gegen die Grundhaltung"""
    out, add = [], []
    for i, (r, t) in enumerate(rest):
        p = parents[i]
        d = spun(POSE.get(i, ()))
        if p < 0:
            D, at = d, t
        else:
            D = mul(add[p], d)
            at = [a + b for a, b in zip(app(add[p], [t[k] - rest[p][1][k] for k in range(3)]), out[p][1])]
        add.append(D)
        out.append((mul(D, r), at))
    return out, add


def parts(d, name, move):
    """je Textur ein Netz: [(Name der Textur, Ecken (Ort, uv), Dreiecke)]; `move` stellt die Knochen des Modells"""
    real = kv.worlds
    kv.worlds = lambda data, h: move(real(data, h), [struct.unpack_from("<4i", data, h + struct.unpack_from("<I", data, h + 0x14)[0] + 64 * i)[1]
                                                     for i in range(struct.unpack_from("<H", data, h + 0x10)[0])])
    try:
        sides = []
        tris, tex = kv.triangles(d, sides=sides)
    finally:
        kv.worlds = real
    meshes = {}
    for (n, t), side in zip(tris, sides):
        verts, idx, seen, both = meshes.setdefault(n, ([], [], {}, []))
        both.append(side == 0)
        for pos, u, v in (t[::-1] if side == 3 else t):
            q = (*(round(x, 3) for x in pos[:3]), round(u, 5), round(v, 5))
            if q not in seen:
                seen[q] = len(verts)
                verts.append(q)
            idx.append(seen[q])
    pictures = {}
    for n in meshes:
        tex.sample(n, 0, 0)
        w, h = tex.cache[n][2:4]
        pictures[n] = (w, h, [(*(c[:3]), min(255, c[3] * 2)) for y in range(h) for x in range(w) for c in (tex.sample(n, (x + .5) / w, (y + .5) / h),)])
    return meshes, pictures


def normals(meshes):
    """je Netz und Ecke; Flaechen, die an derselben Stelle nach innen zeigen (Futter des Mantels), zaehlen nicht mit"""
    at, key, out = {}, lambda q: (round(q[0], 1), round(q[1], 1), round(q[2], 1)), {}
    faces = {}
    for n, (verts, idx, _, _) in meshes.items():
        own = faces[n] = [[0.0] * 3 for _ in verts]
        for k in range(0, len(idx), 3):
            a, b, c = (verts[i][:3] for i in idx[k:k + 3])
            u, v = [b[i] - a[i] for i in range(3)], [c[i] - a[i] for i in range(3)]
            f = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
            for i in idx[k:k + 3]:
                at.setdefault(key(verts[i]), []).append(f)
                own[i] = [x + y for x, y in zip(own[i], f)]
    for n, (verts, *_) in meshes.items():
        out[n] = []
        for q, own in zip(verts, faces[n]):
            s = [sum(f[i] for f in at[key(q)] if sum(x * y for x, y in zip(f, own)) > 0) for i in range(3)]
            l = math.sqrt(sum(x * x for x in s)) or 1
            out[n].append([x / l for x in s])
    return out


def roxas(path):
    kh2, state, found, pictures = kv.Kh2(path), {}, [], {}

    def body(rest, parents):
        state["out"], state["add"] = pose(rest, parents)
        return state["out"]
    models = [("r", "N_EX830", body)]
    for key, (name, hand, steps) in WEAPONS.items():
        def held(rest, parents, hand=hand, steps=steps):
            # der Griff liegt im Ursprung des Modells; die Klinge zeigt in dessen Grundhaltung nach vorn (z)
            grip, D, S = rest[0][1], state["add"][hand], spun(steps)
            at = [a + b for a, b in zip(state["out"][hand][1], app(D, GRIP[0 if hand < 200 else 1]))]
            return [(mul(D, mul(S, r)), [a + b for a, b in zip(app(D, app(S, [t[k] - grip[k] for k in range(3)])), at)]) for r, t in rest]
        models.append((key, name, held))
    for key, name, move in models:
        meshes, pics = parts(kh2.get(f"obj/{name}.mdlx"), key, move)
        normal = normals(meshes)
        for n, (verts, idx, _, both) in sorted(meshes.items()):
            to = key + str(n) if key == "r" else key
            found.append((to, [(*(x / TALL for x in v[:3]), *m, v[3], v[4], 1.0) for v, m in zip(verts, normal[n])], idx, both))
            pictures[to] = pics[n]
    return found, pictures


GRIP = ((10, -2, 1), (-10, -2, 1))  # von der Handwurzel zur Mitte der Faust, links und rechts
TALL = 165.0  # cm, wird zur Hoehe 1


def logo(pw, ph):
    """RGBA-Punkte des Schriftzugs"""
    if mare != "-":
        import l2d
        import language
        from hed import Package
        w, h, sheet = list(l2d.textures(Package(mare).get(language.MARE + "/l2d/days_theatre.l2d")))[2]
        with tempfile.TemporaryDirectory() as folder:
            l2d.png(folder + "/blatt.png", w, h, sheet)
            raw = subprocess.run([ffmpeg, "-v", "error", "-i", folder + "/blatt.png", "-vf",
                                  f"format=rgba,crop=872:550:0:82,premultiply=inplace=1,scale={pw}:{ph}:flags=lanczos,unpremultiply=inplace=1", "-frames:v", "1",
                                  "-pix_fmt", "rgba", "-f", "rawvideo", "-"], capture_output=True, check=True).stdout
        px = [tuple(raw[i:i + 4]) for i in range(0, len(raw), 4)]
    else:
        w, h, big = plain_banner.png(HERE.parent / "art/banner.png")
        px = [(0, 0, 0, 0)] * (pw * ph)
        high = pw * h // w
        for y in range(high):
            for x in range(pw):
                px[(y + (ph - high) // 2) * pw + x] = big[y * h // high * w + x * w // pw]
    return px


def bolt(pw, ph):
    """eigener Zierrat: eine dunkle Dornenranke mit violettem Rand"""
    arc = lambda s: (pw * (.93 - .72 * math.sin(math.pi * (.12 + .60 * s)) ** 1.6), ph * (.03 + .94 * s))
    thick = lambda s: .8 + 4.6 * math.sin(math.pi * min(1, s * .93 + .05)) ** .8
    line = [(*arc(k / 24), *arc((k + 1) / 24), thick(k / 24), thick((k + 1) / 24)) for k in range(24)]
    for k, s in enumerate((.12, .25, .37, .50, .62, .75, .87)):
        (x, y), (x2, y2) = arc(s), arc(s + .02)
        l, side = math.hypot(x2 - x, y2 - y), 1 if k % 2 else -1
        tx, ty = (x2 - x) / l, (y2 - y) / l
        nx, ny, long = -ty * side, tx * side, 15 + 7 * math.sin(math.pi * s)
        mx, my = x + nx * long * .55 - tx * long * .25, y + ny * long * .55 - ty * long * .25
        line += [(x, y, mx, my, thick(s) * .95, thick(s) * .55), (mx, my, x + nx * long * .8 - tx * long * 1.1, y + ny * long * .8 - ty * long * 1.1, thick(s) * .55, .2)]
    out = []
    for y in range(ph):
        for x in range(pw):
            deep = -9.0
            for ax, ay, bx, by, wa, wb in line:
                dx, dy = bx - ax, by - ay
                t = max(0, min(1, ((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy)))
                deep = max(deep, wa + (wb - wa) * t - math.hypot(x - ax - t * dx, y - ay - t * dy))
            k = max(0, min(1, (deep - 1.1) / .9))
            out.append((*(round(e + (c - e) * k) for e, c in zip((118, 92, 176), (20, 17, 30))), int(255 * max(0, min(1, deep + .5)))))
    return out


def scene(path):
    atlas = [(0, 0, 0, 0)] * (T * T)

    def put(px, x, y, pw, ph):
        for j in range(-2, ph + 2):
            for i in range(-2, pw + 2):
                if 0 <= x + i < T and 0 <= y + j < T:
                    atlas[(y + j) * T + x + i] = px[max(0, min(ph - 1, j)) * pw + max(0, min(pw - 1, i))]
    still, si = [], []

    def card(name, cx, cy, wide, z, mirror=False, steps=1, thick=0.0):
        x, y, pw, ph = PLACE[name]
        high = wide * ph / pw
        for s in range(steps):
            Z, base = z + (thick * s / (steps - 1) if steps > 1 else 0), len(still)
            for px, py, u, v in ((-1, -1, 0, ph), (1, -1, pw, ph), (-1, 1, 0, 0), (1, 1, pw, 0)):
                still.append((cx + px * wide / 2, cy + py * high / 2, Z, (x + (pw - u if mirror else u)) / T, 1 - (y + v) / T))
            si.extend((base, base + 1, base + 2, base + 1, base + 3, base + 2))
    put(logo(*PLACE["logo"][2:]), *PLACE["logo"])
    put(bolt(*PLACE["bolt"][2:]), *PLACE["bolt"])
    card("bolt", -7.4, 4.6, 5.4, -7.6)
    card("bolt", 7.4, 4.6, 5.4, -7.6, True)
    card("logo", 0, -4.85, 13.6, 6.0, steps=5, thick=.7)
    found, pictures = roxas(path)
    verts, idx = [], []
    low = min(v[1] for name, vs, *_ in found if name[0] == "r" for v in vs)
    for name, vs, tri, both in found:
        x, y, pw, ph = PLACE[name]
        w, h, px = pictures[name]
        raw = bytes(c for p in px for c in p)
        put(b3.sharpen(b3.baked(b3.resize(raw, w, h, pw, ph), pw, ph, [(vs, tri)]), pw, ph), x, y, pw, ph)
        base = len(verts)
        verts += [(p[0] * SIZE, LOW + (p[1] - low) * SIZE, p[2] * SIZE, (x + p[6] * pw) / T, 1 - (y + p[7] * ph) / T) for p in vs]
        for q in range(0, len(tri), 3):
            a, b, c = (base + i for i in tri[q:q + 3])
            idx += [a, b, c, a, c, b] if both[q // 3] else [a, b, c]
    return atlas, (verts, idx), (still, si)


SIZE, LOW = 10.7, -1.4


def chime(path, rate=32000):
    """ein Menueton von KH2, dann ein eigener gebrochener Akkord wie von einer Spieluhr; zwei Kanaele"""
    import kh2_tones
    n = int(rate * 2.6)
    tone = kh2_tones.Bank(path).render(5)[0][:n]
    top = max(abs(x) for x in tone)
    tone = [x / top * 1.3 for x in tone] + [0.0] * (n - len(tone))
    mix = [tone, list(tone)]
    for k, (when, note) in enumerate(((0, 69), (.16, 72), (.32, 76), (.48, 79), (.64, 84), (.96, 81), (.96, 57), (0, 53))):
        f, start, side = 440 * 2 ** ((note - 69) / 12), int((when + .12) * rate), .5 + .22 * (-1) ** k
        for i in range(start, n):
            t = (i - start) / rate
            s = sum(a * math.exp(-d * t) * math.sin(2 * math.pi * f * m * t) for m, a, d in ((1, 1, 2.2), (2, .32, 3.6), (3.01, .18, 6), (5.4, .07, 14))) * min(1, t * 400)
            mix[0][i] += s * (1 - side)
            mix[1][i] += s * side
    top = max(abs(x) for c in mix for x in c)
    fade = lambda i: min(1, (n - i) / (rate * .5))
    return array.array("h", (int(c[i] / top * 15000 * fade(i)) for i in range(n) for c in mix)).tobytes()


def picture(path, w, h, rgba):
    """PNG ohne fremde Hilfe, denn ffmpeg gibt es nur mit der PC-Fassung"""
    chunk = lambda t, b: struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b))
    rows = b"".join(b"\0" + rgba[y * w * 4:(y + 1) * w * 4] for y in range(h))
    Path(path).write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def symbol(atlas, moving):
    raw = bytes(max(0, min(255, int(c + .5))) for p in atlas for c in p)
    W, H, k = 2000, 1200, 3
    shown = b3.show(({"world": moving, "name": ([], [])}, raw, math.radians(FACE[2]), W, H))
    empty = b3.show(({"world": ([], []), "name": ([], [])}, raw, 0, W, H))
    out = bytearray()
    for y in range(48):
        for x in range(48):
            s = [0.0] * 3
            for j in range(k):
                for i in range(k):
                    o = ((FACE[1] + y * k + j) * W + FACE[0] + x * k + i) * 3
                    glow = max(0, 1 - math.hypot(x - 24, y - 26) / 34)
                    p = shown[o:o + 3] if shown[o:o + 3] != empty[o:o + 3] else (34 + 90 * glow, 26 + 62 * glow, 58 + 118 * glow)
                    s = [a + b for a, b in zip(s, p)]
            edge = min(x, y, 47 - x, 47 - y) < 1
            out += bytes((20, 16, 34) if edge else (min(255, int(c / k / k)) for c in s)) + b"\xff"
    picture(target, 48, 48, bytes(out))


FACE = (928, 168, 24)  # Ausschnitt im Bild mit 2000 x 1200 Punkten, Drehung


def main():
    folder = Path(tempfile.mkdtemp(dir=Path(target).resolve().parent))
    try:
        atlas, moving, still = scene(iso)
        if target.endswith(".png"):
            symbol(atlas, moving)
            return
        picture(folder / "atlas.png", T, T, bytes(max(0, min(255, int(c + .5))) for p in atlas for c in p))
        subprocess.run([b3.TEX, "-r", "-z", "none", "-q", "high", "-f", "etc1a4", "-o", folder / "atlas.etc", folder / "atlas.png"], check=True)
        tex = (folder / "atlas.etc").read_bytes()[4:]
        assert len(tex) == T * T, len(tex)
        template = folder / "vorlage.cgfx"
        template.write_bytes(zlib.decompress(base64.b64decode(plain_banner.TEMPLATE)))
        g = b3.cgfx(template, tex, moving, still)
        shown = b3.check(g)
        print(len(moving[0]), "Ecken", len(moving[1]) // 3, "Dreiecke, CGFX", len(g), "von", 0x80000)
        if len(sys.argv) > 5:
            from multiprocessing import Pool
            raw = bytes(max(0, min(255, int(c + .5))) for p in atlas for c in p)
            n = int(os.environ.get("BILDER", 8))
            with Pool(8) as p:
                Path(sys.argv[5]).write_bytes(b"".join(p.map(b3.show, [(shown, raw, 2 * math.pi * i / n, 400, 240) for i in range(n)])))
            if os.environ.get("NUR_BILD"):
                return
        z = flat.lz11(g)
        assert flat.unlz11(z) == g
        z += bytes(-(0x88 + len(z)) % 32)
        Path(target).write_bytes(b"CBMD" + struct.pack("<2I", 0, 0x88) + bytes(0x84 - 12) + struct.pack("<I", 0x88 + len(z)) + z + flat.cwav(chime(iso), 32000))
        print("Banner", os.path.getsize(target), "Bytes")
    finally:
        for f in folder.iterdir():
            f.unlink()
        folder.rmdir()


if __name__ == "__main__":
    main()
