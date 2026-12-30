"""KH2-Roxas fuer das Banner: liest die Ausgabe einer Testfassung (gestellte Netze b_*.bin, Texturen t_*.bin) und zeichnet sie.
python tools/banner_model.py bogen <ordner> <ziel.png>      Uebersicht aller Haltungen von vorn"""
import glob, math, os, re, struct, subprocess, sys

dot = lambda a, b: a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
cross = lambda a, b: (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
sub = lambda a, b: (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def unit(a):
    l = math.sqrt(dot(a, a)) or 1.0
    return (a[0] / l, a[1] / l, a[2] / l)


def textures(folder):
    out = {}
    for f in glob.glob(folder + "/t_*.bin"):
        d = open(f, "rb").read(); w, h = struct.unpack_from("<2i", d, 96)
        out[int(re.findall(r"t_(\d+)\.bin", f)[0])] = (d[:96].split(b"\0")[0].decode(), w, h, d[104:])
    return out


def meshes(path):
    d, o, out = open(path, "rb").read(), 0, []
    while o < len(d):
        name = d[o:o + 96].split(b"\0")[0].decode(); _, nv, ni, tex, two, soft = struct.unpack_from("<6I", d, o + 96); o += 120
        v = [struct.unpack_from("<12f", d, o + 48 * i) for i in range(nv)]; o += 48 * nv
        i = struct.unpack_from(f"<{ni}I", d, o); o += 4 * ni
        out.append((name, tex, two, v, i))
    return out


def posed(path, yaw=0.0, pitch=0.0):
    """Roxas und seine Waffen, aufrecht und mit dem Gesicht nach +z: [(Name, Textur, zweiseitig, [(x, y, z, nx, ny, nz, u, v, hell)], Dreiecke)]"""
    ms = meshes(path)
    own = [m for m in ms if "roxas" in m[0] or "/ro_w" in m[0]]
    body = [p for m in own if "roxas" in m[0] for p in m[3]]
    if not body: raise ValueError
    up = (0.0, math.cos(TILT), math.sin(TILT))  # die Kamera schaut etwas von oben
    hs = [dot(p, up) for p in body]; low, high = min(hs), max(hs)
    # KH2-Modelle haben keine Normalen: aus den Dreiecken, ueber gleiche Orte gemittelt
    for n, (name, tex, two, v, idx) in enumerate(own):
        s = {}
        key = lambda q: (round(q[0], 4), round(q[1], 4), round(q[2], 4))
        for k in range(0, len(idx), 3):
            a, b, c = (v[i][:3] for i in idx[k:k + 3]); f = cross(sub(b, a), sub(c, a))
            for q in (a, b, c):
                o = s.get(key(q), (0, 0, 0)); s[key(q)] = (o[0] + f[0], o[1] + f[1], o[2] + f[2])
        own[n] = (name, tex, two, [q[:3] + unit(s.get(key(q[:3]), (0, 0, 1))) + q[6:] for q in v], idx)
    # Blick: nach vorn zeigt der Fuss des Haarnetzes am wenigsten; das Gesicht liegt vor der Kopfmitte
    head = next(m for m in own if "roxas" in m[0] and m[1] == FACE)
    skin = next(m for m in own if "roxas" in m[0] and m[1] == EYES)
    centre = lambda m: tuple(sum(q[k] for q in m[3]) / len(m[3]) for k in range(3))
    n = sub(centre(head), centre(skin)); n = sub(n, tuple(dot(n, up) * x for x in up)); front = unit(n); side = cross(up, front)
    mid = [sum(p[k] for p in body) / len(body) for k in range(3)]
    ca, sa, cp, sp = math.cos(yaw), math.sin(yaw), math.cos(pitch), math.sin(pitch)
    size = 1.0 / (high - low); base = dot(mid, side), low, dot(mid, front)

    def turn(q):
        x, y, z = q
        x, z = x * ca + z * sa, z * ca - x * sa
        return x, y * cp - z * sp, z * cp + y * sp
    out = []
    for name, tex, two, v, idx in own:
        w = []
        for p in v:
            q = turn(((dot(p, side) - base[0]) * size, (dot(p, up) - base[1]) * size, (dot(p, front) - base[2]) * size))
            m = turn((dot(p[3:6], side), dot(p[3:6], up), dot(p[3:6], front)))
            w.append(q + unit(m) + (p[6], p[7], p[8] / 255))
        out.append((name, tex, two, w, idx))
    return out


def texel(t, u, v):
    """bilinear, wiederholt"""
    _, w, h, d = t
    x, y = u * w - 0.5, v * h - 0.5; ix, iy = math.floor(x), math.floor(y); fx, fy = x - ix, y - iy
    r = g = b = a = 0.0
    for dx, dy, k in ((0, 0, (1 - fx) * (1 - fy)), (1, 0, fx * (1 - fy)), (0, 1, (1 - fx) * fy), (1, 1, fx * fy)):
        o = (((iy + dy) % h) * w + (ix + dx) % w) * 4; k2 = k * d[o + 3]
        r += k2 * d[o]; g += k2 * d[o + 1]; b += k2 * d[o + 2]; a += k2
    return (r / a, g / a, b / a, a) if a > 0 else (0, 0, 0, 0)


def shade(n):
    key, rim = max(0.0, dot(n, LIGHT)), max(0.0, dot(n, RIM))
    half = max(0.0, dot(n, HALF)) ** 14
    return 0.72 + 0.5 * key, 0.20 * rim + 0.10 * half


LIGHT, RIM = unit((-0.45, 0.6, 0.75)), unit((0.9, 0.35, -0.05))
HALF = unit((-0.22, 0.3, 0.97))
FACE, EYES, TILT = 6, 7, math.radians(12)


def draw(ms, tx, W, H, scale, cx, cy, eye=0.0):
    """z-Puffer; liefert (rgba je Punkt, Tiefe, Nummer des Dreiecks)"""
    col, dep, who = [None] * (W * H), [-1e9] * (W * H), [-1] * (W * H); number = 0
    for name, tex, two, v, idx in ms:
        t = tx[tex]; mask = 128 if "@mask" in t[0] else 8
        P = [(cx + p[0] * scale, cy - p[1] * scale, p[2]) for p in v]
        for k in range(0, len(idx), 3):
            i, j, l = idx[k:k + 3]; number += 1
            (ax, ay, az), (bx, by, bz), (qx, qy, qz) = P[i], P[j], P[l]
            area = (bx - ax) * (qy - ay) - (qx - ax) * (by - ay)
            if abs(area) < 1e-9 or (area > 0 and not two): continue  # Rueckseite
            A, B, C = v[i], v[j], v[l]
            for y in range(max(0, math.ceil(min(ay, by, qy) - .5)), min(H, math.ceil(max(ay, by, qy) - .5))):
                Y = y + .5
                for x in range(max(0, math.ceil(min(ax, bx, qx) - .5)), min(W, math.ceil(max(ax, bx, qx) - .5))):
                    X = x + .5
                    a = ((bx - X) * (qy - Y) - (qx - X) * (by - Y)) / area; b = ((qx - X) * (ay - Y) - (ax - X) * (qy - Y)) / area; c = 1 - a - b
                    if a < 0 or b < 0 or c < 0: continue
                    z, o = a * az + b * bz + c * qz, y * W + x
                    if z <= dep[o]: continue
                    r, g, bl, al = texel(t, a * A[6] + b * B[6] + c * C[6], a * A[7] + b * B[7] + c * C[7])
                    if al < mask: continue
                    n = unit((a * A[3] + b * B[3] + c * C[3], a * A[4] + b * B[4] + c * C[4], a * A[5] + b * B[5] + c * C[5]))
                    if n[2] < 0: n = (n[0], n[1], -n[2])
                    m, s = shade(n)
                    col[o] = (min(255, r * m + 255 * s), min(255, g * m + 250 * s), min(255, bl * m + 265 * s)); dep[o] = z; who[o] = number - 1
    return col, dep, who


def png(rgb, w, h, path, fmt="rgb24", vf=None):
    subprocess.run([os.environ["FF"], "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", fmt, "-s", f"{w}x{h}", "-i", "-", *(["-vf", vf] if vf else []), "-frames:v", "1", path], input=rgb, check=True)


def one(args):
    path, folder, yaw, pitch = args
    try: col, _, _ = draw(posed(path, yaw, pitch), textures(folder), 230, 250, 200, 115, 235)
    except (StopIteration, ValueError): return None
    return b"".join(bytes(int(c) for c in p) if p else b"\xd8\xe0\xec" for p in col)


if __name__ == "__main__" and sys.argv[1] == "bogen":
    from multiprocessing import Pool
    fs = sorted(glob.glob(sys.argv[2] + "/b_*.bin"), key=lambda f: int(re.findall(r"b_(\d+)\.bin", f)[0]))
    with Pool(8) as p: r = [(f, x) for f, x in zip(fs, p.map(one, [(f, sys.argv[2], 0.0, 0.0) for f in fs])) if x]
    print([os.path.basename(f) for f, _ in r])
    cols = 5; r = [x for _, x in r]
    while len(r) % cols: r.append(bytes(230 * 250 * 3))
    rows = [b"".join(im[y * 690:y * 690 + 690] for im in r[k:k + cols] for _ in (0,)) for k in range(0, len(r), cols) for y in range(250)]
    png(b"".join(rows), 230 * cols, 250 * (len(r) // cols), sys.argv[3])
