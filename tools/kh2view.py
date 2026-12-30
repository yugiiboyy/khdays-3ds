"""Zeigt KH2-Modelle als Bild (nur zum Zuordnen).  python tools/kh2view.py <iso> <ziel.png> <Modell>..."""
import math, struct, sys, zlib
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from kh2img import Kh2

U = struct.unpack_from
BLOCKS = ((0, 1, 4, 5, 16, 17, 20, 21), (2, 3, 6, 7, 18, 19, 22, 23), (8, 9, 12, 13, 24, 25, 28, 29), (10, 11, 14, 15, 26, 27, 30, 31))
COLS = [[(y // 2) * 16 + (y & 1) * 2 + (x // 2) * 4 + (x & 1) for x in range(8)] for y in range(8)]


def ct32(x, y, bp, bw):
    return ((bp * 64 + ((y // 32) * bw + x // 64) * 2048 + BLOCKS[y % 32 // 8][x % 64 // 8] * 64 + COLS[y % 8][x % 8]) & 0xFFFFF) * 4


def t8(x, y, bp, bw):
    bx, by = x % 16, y % 16
    wy, wx = ((by & ~3) >> 1) + (by & 1), (bx + ((by + 2) >> 2 & 1) * 4) & 7
    return ((bp * 64 + ((y // 64) * (bw // 2) + x // 128) * 2048 + BLOCKS[y % 64 // 16][x % 128 // 16] * 64 + COLS[wy & 7][wx]) & 0xFFFFF) * 4 \
        + (by >> 1 & 1) + (bx >> 2 & 2)


class Textures:
    def __init__(self, d, at):
        self.gs, self.d, self.at = bytearray(4 << 20), d, at
        pics, sends = U("<I", d, at + 8)[0], at + U("<I", d, at + 20)[0]
        self.infos, self.info = U("<I", d, at + 12)[0], at + U("<I", d, at + 24)[0]
        for p in range(pics + 1):
            s = sends + p * 0x90
            blt, pos, reg = (U("<Q", d, s + k)[0] for k in (0x20, 0x30, 0x40))
            bp, bw, psm = blt >> 32 & 0x3FFF, blt >> 48 & 63, blt >> 56 & 63
            x0, y0, w, h = pos >> 32 & 0x7FF, pos >> 48 & 0x7FF, reg & 0xFFF, reg >> 32 & 0xFFF
            px = at + U("<I", d, s + 0x74)[0]
            if psm == 0:
                for i in range(min(w * h, max(0, (len(d) - px) // 4))):
                    a = ct32(x0 + i % w, y0 + i // w, bp, bw)
                    self.gs[a:a + 4] = d[px + 4 * i:px + 4 * i + 4]
            elif psm == 0x13:
                for i in range(w * h):
                    self.gs[t8(x0 + i % w, y0 + i // w, bp, bw)] = d[px + i]
        self.cache = {}

    def sample(self, n, u, v):
        if n not in self.cache:
            t = U("<Q", self.d, self.info + n * 0xA0 + 112)[0]
            pal = []
            for k in range(256):
                q = (k & ~0x18) | (k & 8) << 1 | (k & 16) >> 1
                a = ct32(q % 16, q // 16, t >> 37 & 0x3FFF, 1)
                pal.append(tuple(self.gs[a:a + 4]))
            self.cache[n] = (t & 0x3FFF, t >> 14 & 63, 1 << (t >> 26 & 15), 1 << (t >> 30 & 15), pal)
        bp, bw, w, h, pal = self.cache[n]
        return pal[self.gs[t8(int(u * w) % w, int(v * h) % h, bp, bw)]]


def vif(s):
    mem, mask, row, col, p = [[0] * 4 for _ in range(1024)], 0, [0] * 4, [0] * 4, 0
    while p + 4 <= len(s):
        imm, num, cmd = U("<HBB", s, p)
        p += 4
        cmd &= 0x7F
        if cmd == 0x20:
            mask = U("<I", s, p)[0]
            p += 4
        elif cmd in (0x30, 0x31):
            (row if cmd == 0x30 else col)[:] = U("<4I", s, p)
            p += 16
        elif cmd >= 0x60:
            n, vl, num = (cmd >> 2 & 3) + 1, cmd & 3, num or 256
            size, code = {0: (4, "I"), 1: (2, "H" if imm & 0x4000 else "h"), 2: (1, "B" if imm & 0x4000 else "b")}[vl]
            for i in range(num):
                v = [x & 0xFFFFFFFF for x in U(f"<{n}{code}", s, p + i * n * size)]
                v = v * 4 if n == 1 else v + [0] * (4 - n)
                q = mem[(imm & 0x3FF) + i & 1023]
                for c in range(4):
                    m = mask >> 2 * (min(i, 3) * 4 + c) & 3 if cmd & 0x10 else 0
                    if m == 0:
                        q[c] = v[c]
                    elif m == 1:
                        q[c] = row[c]
                    elif m == 2:
                        q[c] = col[min(i, 3)]
            p += num * n * size + 3 & ~3
    return mem


def worlds(d, h):
    out, table = [], h + U("<I", d, h + 0x14)[0]
    for i in range(U("<H", d, h + 0x10)[0]):
        v = U("<4i12f", d, table + 64 * i)
        r = [[float(a == b) for b in range(3)] for a in range(3)]
        for ax, ang in enumerate(v[8:11]):
            c, s, j, k = math.cos(ang), math.sin(ang), (ax + 1) % 3, (ax + 2) % 3
            r[j], r[k] = [c * r[j][q] - s * r[k][q] for q in range(3)], [s * r[j][q] + c * r[k][q] for q in range(3)]
        r = [[r[a][b] * v[4 + b] for b in range(3)] for a in range(3)]
        t = list(v[12:15])
        if v[1] >= 0:
            R, T = out[v[1]]
            r, t = [[sum(R[a][q] * r[q][b] for q in range(3)) for b in range(3)] for a in range(3)], \
                [sum(R[a][q] * t[q] for q in range(3)) + T[a] for a in range(3)]
        out.append((r, t))
    return out


f32 = lambda x: struct.unpack("<f", struct.pack("<I", x))[0]


def triangles(d, parts=None, sides=None):
    """parts: Liste, in die je Dreieck (Teil, Knochen der drei Ecken) kommt; sides: ebenso 0 (beidseitig), 2 oder 3 (Umlaufsinn)"""
    n, model, tex = U("<I", d, 4)[0], None, None
    for i in range(n):
        t, at, size = U("<H", d, 16 + 16 * i)[0], *U("<II", d, 24 + 16 * i)
        if t == 4 and size and model is None:
            model = at + 0x90
        if t == 7 and size and tex is None:
            tex = at
    W, h, out = worlds(d, model), model, []
    for s in range(U("<H", d, h + 0x1C)[0]):
        e = h + 0x20 + 32 * s
        texture, p, stream, mats = U("<I", d, e + 4)[0], h + U("<I", d, e + 0x10)[0], bytearray(), []
        while True:
            tag = U("<Q", d, p)[0]
            qwc, kind, addr = tag & 0xFFFF, tag >> 28 & 7, tag >> 32
            if kind == 3 and qwc == 4:
                mats.append((U("<I", d, p + 12)[0] & 0x3FF, addr))
            elif kind == 3:
                stream += d[p + 8:p + 16] + d[h + addr:h + addr + qwc * 16]
            elif kind == 1:
                stream += d[p + 8:p + 16 + qwc * 16]
                p += qwc * 16
                mem = vif(bytes(stream))
                mats.sort()
                bone = []
                for m in range(mem[3][3]):
                    bone += [mats[m][1] if m < len(mats) else 0] * mem[mem[1][2] + m // 4][m % 4]

                def put(i):
                    q = [f32(x) for x in mem[mem[3][1] + i]]
                    w = q[3] if mem[2][2] else 1.0
                    R, T = W[bone[i]]
                    return [sum(R[a][k] * q[k] for k in range(3)) + T[a] * w for a in range(3)]
                verts, own, lst = [], [], mem[3][2]
                if mem[2][2]:
                    for g in range(mem[2][2]):
                        c = mem[mem[2][3] + g // 4][g % 4] & 0xFF
                        for k in range(c):
                            ps = [put(mem[lst + (k * (g + 1) + i) // 4][(k * (g + 1) + i) % 4]) for i in range(g + 1)]
                            verts.append([sum(x) for x in zip(*ps)])
                            own.append(max(((f32(mem[mem[3][1] + j][3]), bone[j]) for j in [mem[lst + (k * (g + 1) + i) // 4][(k * (g + 1) + i) % 4] for i in range(g + 1)]))[1])
                        lst += (c * (g + 1) + 3) // 4
                strip, owner = [], []
                for k in range(mem[1][0]):
                    q = mem[mem[1][1] + k]
                    uv = [((x & 0xFFFF) ^ 0x8000) - 0x8000 for x in q[:2]]
                    i = q[2] & 0xFFFF
                    strip.append((verts[i] if verts else put(i), uv[0] / 4096, uv[1] / 4096))
                    owner.append(own[i] if own else bone[i])
                    if k >= 2 and q[3] & 0xF0 != 0x10:
                        out.append((texture, strip[-3:]))
                        if sides is not None:
                            sides.append((q[3] & 0xF0) >> 4)
                        if parts is not None:
                            parts.append((s, owner[-3:]))
                stream, mats = bytearray(), []
            else:
                break
            p += 16
        # naechster Teil
    return out, Textures(d, tex) if tex else None


def draw(d, size, back=False):
    tris, tex = triangles(d)
    pts = [v[0] for _, t in tris for v in t]
    lo, hi = [min(p[k] for p in pts) for k in range(3)], [max(p[k] for p in pts) for k in range(3)]
    s = (size - 4) / max(hi[1] - lo[1], hi[0] - lo[0], 1)
    img, depth = [[(40, 44, 60)] * size for _ in range(size)], [[-1e9] * size for _ in range(size)]
    for n, t in tris:
        q = [((v[0][0] - (lo[0] + hi[0]) / 2) * s * (-1 if back else 1) + size / 2, (hi[1] - v[0][1]) * s + 2,
              -v[0][2] if back else v[0][2], v[1], v[2]) for v in t]
        (x0, y0, *_), (x1, y1, *_), (x2, y2, *_) = q
        area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0)
        if abs(area) < 1e-6:
            continue
        for y in range(max(0, int(min(y0, y1, y2))), min(size - 1, int(max(y0, y1, y2)) + 1) + 1):
            for x in range(max(0, int(min(x0, x1, x2))), min(size - 1, int(max(x0, x1, x2)) + 1) + 1):
                a = ((x1 - x) * (y2 - y) - (x2 - x) * (y1 - y)) / area
                b = ((x2 - x) * (y0 - y) - (x0 - x) * (y2 - y)) / area
                c = 1 - a - b
                if a < 0 or b < 0 or c < 0:
                    continue
                z = a * q[0][2] + b * q[1][2] + c * q[2][2]
                if z <= depth[y][x]:
                    continue
                r = tex.sample(n, a * q[0][3] + b * q[1][3] + c * q[2][3], a * q[0][4] + b * q[1][4] + c * q[2][4]) if tex and n < tex.infos else (200, 200, 200, 128)
                if r[3] < 40:
                    continue
                depth[y][x], img[y][x] = z, tuple(min(255, k * 5 // 4) for k in r[:3])
    return img, len(tris), [round(a - b) for a, b in zip(hi, lo)]


def png(path, rows):
    raw = b"".join(b"\0" + bytes(c for p in r for c in p) for r in rows)
    ch = lambda t, b: struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b))
    Path(path).write_bytes(b"\x89PNG\r\n\x1a\n" + ch(b"IHDR", struct.pack(">IIBBBBB", len(rows[0]), len(rows), 8, 2, 0, 0, 0)) + ch(b"IDAT", zlib.compress(raw)) + ch(b"IEND", b""))


if __name__ == "__main__":
    k, size, cols, sheet, line = Kh2(sys.argv[1]), 190, 6, [], []
    for i, m in enumerate(sys.argv[3:]):
        try:
            img, n, dim = draw(k.get("obj/" + m + ".mdlx"), size)
            print(i, m, n, "Dreiecke", dim)
        except Exception as e:  # ein unlesbares Modell soll die Uebersicht nicht verhindern
            img = [[(120, 0, 0)] * size for _ in range(size)]
            print(i, m, "nicht lesbar:", repr(e))
        line.append(img)
        if len(line) == cols or i == len(sys.argv) - 4:
            sheet += [sum((im[y] for im in line), []) + [(0, 0, 0)] * size * (cols - len(line)) for y in range(size)]
            line = []
    png(sys.argv[2], sheet)
