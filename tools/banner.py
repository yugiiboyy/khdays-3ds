"""3D-Banner (oberer Bildschirm) aus einem gelieferten Bild: python tools/banner.py <bild.jpg> <vorlage.cgfx> <ton.pcm> <ziel.bnr> [vorschau]
Das Bild wird in drei Ebenen getrennt (Figur, Herz mit Krone, Schriftzug); die Figur ist ein gewoelbtes Netz, die anderen haben Dicke.
Die CGFX-Vorlage (ein Rechteck, von bannertool) bleibt im Aufbau gleich: nur Ecken, Dreiecke, Textur und Groessen sind neu."""
import math, os, struct, subprocess, sys
from collections import deque
from pathlib import Path

FF = os.environ["FF"]
S = 1
K = 2 // S
# der Schriftzug, im Bild nachgefahren
LOGO = [
    [(24, 885), (17, 853), (18, 830), (30, 810), (50, 797), (75, 775), (90, 747), (100, 713), (112, 692), (114, 747), (113, 812), (143, 801), (187,
     776), (240, 737), (217, 777), (192, 813), (190, 836), (213, 826), (237, 817), (231, 849), (247, 833), (263, 795), (269, 803), (271, 839), (300,
     834), (289, 821), (333, 824), (377, 831), (405, 842), (419, 854), (440, 831), (433, 814), (467, 802), (507, 799), (550, 804), (577, 819), (600,
     822), (600, 947), (567, 947), (537, 1008), (520, 973), (500, 957), (480, 943), (459, 964), (433, 940), (418, 921), (403, 943), (367, 960), (333,
     947), (300, 957), (272, 931), (263, 957), (234, 967), (238, 950), (227, 937), (227, 988), (207, 960), (197, 943), (183, 963), (213, 986), (267,
     1016), (300, 1032), (353, 1052), (417, 1070), (500, 1077), (563, 1080), (500, 1093), (450, 1096), (383, 1091), (327, 1078), (283, 1061), (233,
     1040), (193, 1025), (160, 1015), (140, 1015), (113, 1025), (125, 1000), (123, 980), (113, 963), (114, 1013), (112, 1092), (99, 1050), (86, 1013),
     (66, 987), (43, 972), (20, 965), (50, 949), (63, 933), (66, 900), (65, 835), (43, 847), (33, 860)],
    [(570, 820), (597, 829), (621, 842), (638, 863), (644, 887), (640, 910), (624, 934), (613, 947), (570, 947)],
    [(645, 880), (641, 857), (649, 833), (679, 813), (701, 786), (711, 756), (725, 731), (728, 780), (726, 848), (743, 826), (760, 809), (772, 783),
     (775, 834), (803, 830), (830, 835), (847, 852), (870, 832), (887, 812), (902, 784), (904, 835), (923, 827), (946, 825), (939, 801), (970, 825),
     (1000, 839), (1020, 837), (1020, 805), (1037, 822), (1050, 804), (1090, 782), (1117, 750), (1157, 690), (1138, 754), (1105, 865), (1131, 893),
     (1138, 920), (1128, 948), (1097, 968), (1071, 981), (1060, 997), (1075, 1029), (1047, 1018), (1013, 1016), (980, 1028), (920, 1051), (853, 1078),
     (787, 1093), (737, 1098), (687, 1096), (650, 1088), (620, 1082), (687, 1075), (737, 1069), (787, 1059), (853, 1039), (903, 1015), (953, 989),
     (1000, 961), (963, 964), (940, 947), (937, 987), (917, 961), (904, 951), (901, 988), (883, 964), (873, 944), (843, 949), (823, 944), (800, 944),
     (778, 972), (773, 954), (743, 961), (727, 1013), (717, 1018), (703, 987), (687, 964), (670, 947), (639, 935), (667, 923), (680, 907), (680, 873),
     (660, 875), (650, 893)],
]
TEXT = [
    [(297, 953), (320, 942), (363, 949), (383, 942), (448, 942), (450, 953), (467, 945), (510, 945), (521, 963), (567, 943), (582, 935), (600, 942),
     (600, 1041), (527, 1035), (503, 1025), (493, 1035), (453, 1041), (417, 1035), (383, 1038), (333, 1035), (293, 1041), (265, 1024), (265, 1009),
     (283, 999), (300, 999), (293, 973)],
    [(570, 939), (583, 937), (627, 945), (638, 972), (653, 949), (697, 940), (737, 945), (761, 962), (767, 985), (803, 980), (853, 982), (915, 982),
     (908, 997), (905, 1035), (870, 1035), (847, 1051), (823, 1065), (797, 1065), (787, 1047), (800, 1038), (753, 1041), (670, 1041), (615, 1034),
     (612, 1013), (598, 1001), (599, 1027), (583, 1041), (570, 1041)],
]
CROWN = [(518, 675), (530, 700), (536, 762), (644, 762), (650, 700), (662, 675), (634, 696), (606, 690), (590, 655), (574, 690), (546, 696)]


def inside(poly, x, y):
    r = False
    for (ax, ay), (bx, by) in zip(poly, poly[1:] + poly[:1]):
        if (ay > y) != (by > y) and x < (bx - ax) * (y - ay) / (by - ay) + ax:
            r = not r
    return r


def raw(args, fmt):
    return subprocess.run([FF, "-v", "error", *args, "-f", "rawvideo", "-pix_fmt", fmt, "-"], capture_output=True, check=True).stdout


def layers(path):
    w, h = 1170 // S, 1388 // S
    px = raw(["-i", path, "-vf", f"scale={w}:{h}:flags=area"], "rgb24")
    rgb = [tuple(px[i:i + 3]) for i in range(0, len(px), 3)]
    N = w * h
    near = lambda i: [j for j, ok in ((i - 1, i % w), (i + 1, i % w < w - 1), (i - w, i >= w), (i + w, i < N - w)) if ok]
    logo, heart = bytearray(N), bytearray(N)
    for y in range(h):
        for x in range(w):
            i, X, Y = y * w + x, x * S + S // 2, y * S + S // 2
            if 680 < Y < 1110 and any(inside(p, X, Y) for p in LOGO):
                logo[i] = 1
            elif 930 < Y < 1080 and any(inside(p, X, Y) for p in TEXT):
                logo[i] = 2
            r, g, b = rgb[i]
            if Y > 640 and 262 < X < 922 and not logo[i]:
                if inside(CROWN, X, Y) or (r > 150 and r - b > 62 and r - g > 28 and g < 200 and not (380 < X < 545 and 725 < Y < 900 and g > 120)) or (Y > 1085 and r > 150 and r - b > 32):
                    heart[i] = 1
    # nur das groesste zusammenhaengende Stueck und seine Teile ueber 300 Bildpunkte; Loecher durch Glanz schliessen
    seen = bytearray(N)
    for s in range(N):
        if heart[s] and not seen[s]:
            part, q = [], deque([s]); seen[s] = 1
            while q:
                i = q.popleft(); part.append(i)
                for j in near(i):
                    if heart[j] and not seen[j]:
                        seen[j] = 1; q.append(j)
            if len(part) < 300 * K * K:
                for i in part: heart[i] = 0
    # Hintergrund: Weiss, das vom Rand her oder in grossen Flaechen zusammenhaengt
    white = bytearray(1 if min(p) >= 236 else 0 for p in rgb)
    back, seen = bytearray(N), bytearray(N)
    for s in range(N):
        if white[s] and not seen[s] and logo[s] != 1:
            part, q, edge = [], deque([s]), False; seen[s] = 1
            while q:
                i = q.popleft(); part.append(i)
                edge = edge or i % w in (0, w - 1) or i // w in (0, h - 1)
                for j in near(i):
                    if white[j] and not seen[j] and logo[j] != 1:
                        seen[j] = 1; q.append(j)
            if edge or len(part) > 60 * K * K or logo[s] == 2:
                for i in part: back[i] = 1
    # im Schriftzug: Weiss nur dort Hintergrund, wo es an den Aussenrand der Maske stoesst
    q = deque(i for i in range(N) if logo[i] == 1 and white[i] and any(back[j] for j in near(i)))
    for i in q: back[i] = 2
    while q:
        i = q.popleft()
        for j in near(i):
            if logo[j] == 1 and white[j] and not back[j]:
                back[j] = 2; q.append(j)
    # Deckung am Rand aus der Helligkeit: dunkle Figuren auf Weiss
    alpha = [0.0 if back[i] else 1.0 for i in range(N)]
    for _ in range(2 * K):
        for i in [i for i in range(N) if alpha[i] > 0 and any(alpha[j] == 0 for j in near(i))]:
            m = min(rgb[i])
            if m > 90 and not heart[i]:
                alpha[i] = min(alpha[i], max(0.02, (250 - m) / 200))
                rgb[i] = tuple(max(0, int((c - 255 * (1 - alpha[i])) / alpha[i])) if alpha[i] > 0.1 else 40 for c in rgb[i])
    # was hinter den vorderen Ebenen liegt, von deren Raendern her auffuellen (sieht man nur als schmalen Streifen)
    def behind(a, cover, wide, deep):
        hole = bytearray(1 if x else 0 for x in cover)
        for _ in range(wide):
            hole = bytearray(1 if hole[i] or any(hole[j] for j in near(i)) else 0 for i in range(N))
        col, a = list(rgb), [0.0 if hole[i] else a[i] for i in range(N)]
        front = deque(i for i in range(N) if hole[i] and any(not hole[j] for j in near(i)))
        depth = {i: 0 for i in front}
        while front:
            i = front.popleft()
            if depth[i] > deep: continue
            src = [j for j in near(i) if not hole[j]]
            full = [j for j in src if a[j] > 0.3]
            if full: col[i] = tuple(sum(col[j][c] for j in full) // len(full) for c in range(3))
            if src: a[i] = float(sum(a[j] for j in src) / len(src) > 0.4 and min(col[i]) < 205)
            hole[i] = 0
            for j in near(i):
                if hole[j] and j not in depth:
                    depth[j] = depth[i] + 1; front.append(j)
        seen = bytearray(N)  # Kruemel weg
        for s in range(N):
            if a[s] > 0 and not seen[s]:
                part, q = [], deque([s]); seen[s] = 1
                while q:
                    i = q.popleft(); part.append(i)
                    for j in near(i):
                        if a[j] > 0 and not seen[j]:
                            seen[j] = 1; q.append(j)
                if len(part) < 900 * K * K:
                    for i in part: a[i] = 0.0
        return col, a
    fig = behind(alpha, [logo[i] or heart[i] for i in range(N)], 3 * K, 18 * K)
    mid = behind([alpha[i] if heart[i] else 0.0 for i in range(N)], logo, K, 14 * K)
    pick = lambda m: ([rgb[i] for i in range(N)], [alpha[i] if m[i] else 0.0 for i in range(N)])
    return w, h, [fig, mid, pick(logo)]


def bleed(col, a, w, h, n=6):
    """Farbe unter die durchsichtigen Raender ziehen, sonst wird die Kante beim Verkleinern hell"""
    col, ok = list(col), [x > 0.35 for x in a]
    for _ in range(n):
        new = []
        for i in range(w * h):
            if not ok[i]:
                src = [j for j in (i - 1, i + 1, i - w, i + w) if 0 <= j < w * h and ok[j] and abs(j % w - i % w) < 2]
                if src: new.append((i, tuple(sum(col[j][c] for j in src) // len(src) for c in range(3))))
        for i, c in new: col[i] = c; ok[i] = True
    return col


def box(a, w, h):
    xs = [i % w for i in range(w * h) if a[i] > 0.1]; ys = [i // w for i in range(w * h) if a[i] > 0.1]
    return max(0, min(xs) - 1), max(0, min(ys) - 1), min(w, max(xs) + 2), min(h, max(ys) + 2)


def shrink(col, a, w, b, tw, th):
    """Flaechenmittel mit Deckung gewichtet"""
    x0, y0, x1, y1 = b; out = []
    for ty in range(th):
        ya, yb = y0 + (y1 - y0) * ty / th, y0 + (y1 - y0) * (ty + 1) / th
        for tx in range(tw):
            xa, xb = x0 + (x1 - x0) * tx / tw, x0 + (x1 - x0) * (tx + 1) / tw
            s, area, c = 0.0, 0.0, [0.0, 0.0, 0.0]; plain = [0.0, 0.0, 0.0]
            for y in range(int(ya), min(y1, math.ceil(yb))):
                wy = min(y + 1, yb) - max(y, ya)
                for x in range(int(xa), min(x1, math.ceil(xb))):
                    k = wy * (min(x + 1, xb) - max(x, xa)); i = y * w + x
                    area += k; s += k * a[i]
                    for q in range(3): c[q] += k * a[i] * col[i][q]; plain[q] += k * col[i][q]
            out.append(tuple((c[q] / s if s > 0.02 else plain[q] / area) for q in range(3)) + (255 * s / area,))
    return out


TW, TH = 512, 256


def morton(x, y):
    return sum(((x >> i & 1) << 2 * i) | ((y >> i & 1) << 2 * i + 1) for i in range(3))


def build(path):
    w, h, ls = layers(path)
    tex = [(0, 0, 0, 0)] * (TW * TH)
    k = 16.8 / h  # Einheiten je Bildpunkt; die Vorlage zeigt 26 x 13 Einheiten
    place = [(0, 0, 268, 256), (270, 0, 150, 160), (270, 162, 242, 94)]
    verts, idx, info = [], [], []
    at = lambda x, y, z: ((x - w / 2) * k, 9.0 - y * k, z)
    for n, ((col, a), (px, py, pw, ph)) in enumerate(zip(ls, place)):
        b = box(a, w, h)
        small = shrink(bleed(col, a, w, h), a, w, b, pw - 2, ph - 2)
        for y in range(ph - 2):
            for x in range(pw - 2): tex[(py + 1 + y) * TW + px + 1 + x] = small[y * (pw - 2) + x]
        x0, y0, x1, y1 = b
        uv = lambda x, y: ((px + 1 + (x - x0) / (x1 - x0) * (pw - 2)) / TW, 1 - (py + 1 + (y - y0) / (y1 - y0) * (ph - 2)) / TH)
        info.append((b, small, pw - 2, ph - 2))
        if n == 0:  # gewoelbtes Netz: die Koerpermitte kommt nach vorn, Blitze bleiben hinten
            G = 13
            solid = [1.0 if q > 0.5 else 0.0 for q in a]
            def bulge(x, y):
                R, s, t = 44, 0.0, 0
                for dy in range(-R, R + 1, 6):
                    for dx in range(-R, R + 1, 6):
                        if dx * dx + dy * dy <= R * R:
                            t += 1; X, Y = int(x + dx), int(y + dy)
                            if 0 <= X < w and 0 <= Y < h: s += solid[Y * w + X]
                return max(0.0, s / t - 0.32) * 4.2
            base = len(verts)
            for j in range(G):
                for i in range(G):
                    x, y = x0 + (x1 - x0) * i / (G - 1), y0 + (y1 - y0) * j / (G - 1)
                    verts.append(at(x, y, -2.4 + bulge(x, y)) + uv(x, y))
            for j in range(G - 1):
                for i in range(G - 1):
                    p = base + j * G + i
                    idx += [p + G, p + G + 1, p, p + G + 1, p + 1, p]
        else:
            z0, steps, thick = ((0.75, 3, 0.45), (2.2, 5, 0.75))[n - 1]
            for s in range(steps):
                z, base = z0 + thick * s / (steps - 1), len(verts)
                for x, y in ((x0, y1), (x1, y1), (x0, y0), (x1, y0)): verts.append(at(x, y, z) + uv(x, y))
                idx += [base, base + 1, base + 2, base + 1, base + 3, base + 2]
    assert len(verts) <= 256, len(verts)
    return tex, verts, idx


def rgba4(tex):
    bayer = (0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5)
    out = bytearray(TW * TH * 2)
    for y in range(TH):
        for x in range(TW):
            p, d = tex[y * TW + x], (bayer[(y & 3) * 4 + (x & 3)] + 0.5) / 16
            q = [min(15, max(0, int(c / 17 + d))) for c in p[:3]] + [min(15, int(p[3] / 17 + 0.5))]
            struct.pack_into("<H", out, 2 * (((y // 8) * (TW // 8) + x // 8) * 64 + morton(x & 7, y & 7)), q[0] << 12 | q[1] << 8 | q[2] << 4 | q[3])
    return bytes(out)


def cgfx(template, tex, verts, idx):
    t = Path(template).read_bytes()
    u = lambda o: struct.unpack_from("<I", t, o)[0]
    assert t[:4] == b"CGFX" and t[0x14F8:0x14FC] == b"IMAG" and (u(0xE10), u(0xE48), u(0x1024), u(0x1028), u(0x1050)) == (6, 0x50, 0x80, 0x100, 0x10000)
    g = bytearray(t[:0x1500])
    ib = bytes(idx); ib += bytes(-len(ib) % 8)
    vb = b"".join(struct.pack("<5f", *v) for v in verts)
    v_at = 0x1500 + len(ib); t_at = (v_at + len(vb) + 127) & ~127
    g += ib + vb; g += bytes(t_at - len(g)) + rgba4(tex)
    put = lambda o, *v: struct.pack_into(f"<{len(v)}I", g, o, *v)
    put(0xE10, len(idx), 0x1500 - 0xE14)
    put(0xE48, len(vb), v_at - 0xE4C)
    put(0x1024, TH, TW); put(0x1048, TH, TW, TW * TH * 2, t_at - 0x1054)
    put(0x0C, len(g)); put(0x14FC, len(g) - 0x14F8)
    lo, hi = ([f(v[c] for v in verts) for c in range(3)] for f in (min, max))
    struct.pack_into("<3f", g, 0xD98, *((a + b) / 2 for a, b in zip(lo, hi)))
    struct.pack_into("<3f", g, 0xDC8, *(b - a for a, b in zip(lo, hi)))
    return bytes(g)


def lz11(d):
    out, last, i, n = bytearray(b"\x11" + len(d).to_bytes(3, "little")), {}, 0, len(d)
    while i < n:
        flag_at, flag = len(out), 0; out.append(0)
        for bit in range(8):
            if i >= n: break
            best, dist = 0, 0
            for p in reversed(last.get(d[i:i + 3], ())):
                if i - p > 4096: break
                l = 3
                while l < 272 and i + l < n and d[p + l] == d[i + l]: l += 1
                if l > best: best, dist = l, i - p
                if best == 272: break
            step = 1
            if best >= 3 and dist >= 2:
                flag |= 128 >> bit; step = best; q = dist - 1
                if best <= 16: out += bytes(((best - 1) << 4 | q >> 8, q & 255))
                else: v = best - 17; out += bytes((v >> 4, (v & 15) << 4 | q >> 8, q & 255))
            else: out.append(d[i])
            for j in range(i, i + step):
                l = last.setdefault(d[j:j + 3], deque(maxlen=24)); l.append(j)
            i += step
        out[flag_at] = flag
    return bytes(out)


def unlz11(s):
    n, o, i = int.from_bytes(s[1:4], "little"), bytearray(), 4
    while len(o) < n:
        f = s[i]; i += 1
        for k in range(8):
            if len(o) >= n: break
            if f << k & 128:
                t = s[i] >> 4
                if t == 0: l, d, i = ((s[i] & 15) << 4 | s[i + 1] >> 4) + 17, ((s[i + 1] & 15) << 8 | s[i + 2]) + 1, i + 3
                elif t == 1: l, d, i = ((s[i] & 15) << 12 | s[i + 1] << 4 | s[i + 2] >> 4) + 273, ((s[i + 2] & 15) << 8 | s[i + 3]) + 1, i + 4
                else: l, d, i = t + 1, ((s[i] & 15) << 8 | s[i + 1]) + 1, i + 2
                for _ in range(l): o.append(o[-d])
            else: o.append(s[i]); i += 1
    return bytes(o)


def cwav(pcm, rate):
    """zwei Kanaele, 16 Bit (mit nur einem laedt das HOME-Menue das Modell moeglicherweise nicht)"""
    n = len(pcm) // 4
    ch = [b"".join(pcm[4 * k + 2 * c:4 * k + 2 * c + 2] for k in range(n)) for c in (0, 1)]
    size = 2 * n + -2 * n % 32; data = 0x20 + 2 * size
    head = b"CWAV" + struct.pack("<2H3I", 0xFEFF, 0x40, 0x2010000, 0xA0 + data, 2) + struct.pack("<6I", 0x7000, 0x40, 0x60, 0x7001, 0xA0, data)
    info = b"INFO" + struct.pack("<7I", 0x60, 1, rate, 0, n, 0, 2) + struct.pack("<4I", 0x7100, 0x14, 0x7100, 0x28)
    for c in (0, 1): info += struct.pack("<5I", 0x1F00, 0x18 + c * size, 0, 0xFFFFFFFF, 0)
    body = b"DATA" + struct.pack("<I", data) + bytes(0x18) + b"".join(c + bytes(size - len(c)) for c in ch)
    return head + bytes(0x40 - len(head)) + info + bytes(0x60 - len(info)) + body


def view(tex, verts, idx, angle, W=400, H=240, eye=0.0, bg=((214, 224, 236), (246, 248, 250))):
    """Vorschau: so etwa steht das Modell auf dem oberen Bildschirm"""
    ca, sa = math.cos(angle), math.sin(angle); P = []
    for x, y, z, u, v in verts:
        X, Z = x * ca + z * sa, z * ca - x * sa
        f = 60.0 / (60.0 - Z)
        P.append((W / 2 + (X - eye) * f * 9.85 + eye * 9.85, H / 2 - 8 - y * f * 9.85, Z, u, v))
    img = [[tuple(bg[0][c] + (bg[1][c] - bg[0][c]) * y / H for c in range(3))] * W for y in range(H)]
    for t in range(0, len(idx), 3):
        (ax, ay, _, au, av), (bx, by, _, bu, bv), (cx, cy, _, cu, cv) = (P[i] for i in idx[t:t + 3])
        area = (bx - ax) * (cy - ay) - (cx - ax) * (by - ay)
        if abs(area) < 1e-6: continue
        for y in range(max(0, math.ceil(min(ay, by, cy) - .5)), min(H, math.ceil(max(ay, by, cy) - .5))):
            for x in range(max(0, math.ceil(min(ax, bx, cx) - .5)), min(W, math.ceil(max(ax, bx, cx) - .5))):
                X, Y = x + .5, y + .5
                a = ((bx - X) * (cy - Y) - (cx - X) * (by - Y)) / area; b = ((cx - X) * (ay - Y) - (ax - X) * (cy - Y)) / area; c = 1 - a - b
                if a < 0 or b < 0 or c <= 0: continue
                U, V = (a * au + b * bu + c * cu) * TW - .5, (1 - (a * av + b * bv + c * cv)) * TH - .5
                ix, iy = int(U), int(V); fx, fy = U - ix, V - iy
                q = [0.0] * 4
                for dx, dy, k in ((0, 0, (1 - fx) * (1 - fy)), (1, 0, fx * (1 - fy)), (0, 1, (1 - fx) * fy), (1, 1, fx * fy)):
                    p = tex[min(TH - 1, iy + dy) * TW + min(TW - 1, ix + dx)]
                    for e in range(4): q[e] += k * p[e]
                al = q[3] / 255
                if al > 0.01: img[y][x] = tuple(img[y][x][e] * (1 - al) + q[e] * al for e in range(3))
    return bytes(int(max(0, min(255, c))) for r in img for p in r for c in p)


if __name__ == "__main__":
    src, template, sound, target = sys.argv[1:5]
    tex, verts, idx = build(src)
    g = cgfx(template, tex, verts, idx); z = lz11(g); assert unlz11(z) == g and len(g) <= 0x80000
    z += bytes(-(0x88 + len(z)) % 32)
    snd = cwav(Path(sound).read_bytes(), 32728)
    Path(target).write_bytes(b"CBMD" + struct.pack("<2I", 0, 0x88) + bytes(0x84 - 12) + struct.pack("<I", 0x88 + len(z)) + z + snd)
    print(len(verts), "Ecken", len(idx) // 3, "Dreiecke, CGFX", len(g), "gepackt", len(z), "Banner", os.path.getsize(target))
    if len(sys.argv) > 5:
        from multiprocessing import Pool
        A = [math.radians(13) * math.sin(2 * math.pi * i / 24) for i in range(24)]
        with Pool(8) as p: fr = p.starmap(view, [(tex, verts, idx, a) for a in A])
        Path(sys.argv[5] + ".rgb").write_bytes(b"".join(fr))
        flat = bytes(int(max(0, min(255, c))) for p in tex for c in p)
        Path(sys.argv[5] + "_textur.rgba").write_bytes(flat)
