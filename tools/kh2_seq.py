"""2D-Bilder und Bildfolgen aus KH2 (IMGD/IMGZ, SEQD, LAYD) aus der eigenen ISO lesen und zeichnen.
Rechenweg der Folgen nach assets/src/kh2_sequence.cpp aus khdays-port (MIT)."""
import math, struct, sys, zlib
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from kh2view import ct32, t8  # noqa: E402

U = struct.unpack_from


def bar(d):
    return [(U("<H", d, 16 + i * 16)[0], U("<4s", d, 20 + i * 16)[0].decode("latin1").strip("\0"),
             d[U("<I", d, 24 + i * 16)[0]:][:U("<I", d, 28 + i * 16)[0]]) for i in range(U("<I", d, 4)[0])]


def part(d, kind, name):
    return next(b for t, n, b in bar(d) if t == kind and n == name)


class Image:
    """rgba: Bytes, Deckkraft 0-255"""
    def __init__(self, b):
        pix, size, pal, psize = U("<4I", b, 8)
        self.w, self.h = U("<2H", b, 28)
        fmt, w, h = U("<H", b, 0x26)[0], self.w, self.h
        data = b[pix:pix + size]
        if U("<I", b, 0x3C)[0] == 7:  # als CT32 geladen, als T8/T4 gelesen
            gs, out = bytearray(4 << 20), bytearray(size)
            bw = max(1, w // 64)
            if fmt == 0x13:
                cw, ch = w // 2, h // 2
                for i in range(cw * ch):
                    a = ct32(i % cw, i // cw, 0, max(1, bw // 2)); gs[a:a + 4] = data[i * 4:i * 4 + 4]
                for i in range(w * h):
                    out[i] = gs[t8(i % w, i // w, 0, bw)]
            else:
                cw, ch = w // 2, h // 4
                for i in range(cw * ch):
                    a = ct32(i % cw, i // cw, 0, max(1, bw // 2)); gs[a:a + 4] = data[i * 4:i * 4 + 4]
                for i in range(w * h):
                    n = t4(i % w, i // w, bw)
                    out[i >> 1] |= (gs[n >> 1] >> (n & 1) * 4 & 15) << (i & 1) * 4
            data = out
        n = psize // 4
        cols = []
        for k in range(n):
            q = (k & ~0x18) | (k & 8) << 1 | (k & 16) >> 1 if n >= 256 else k
            r, g, bl, a = b[pal + q * 4:pal + q * 4 + 4]
            cols.append(bytes((r, g, bl, min(255, a * 255 // 128))))
        self.pal = cols
        self.index = data if fmt == 0x13 else bytes(x for v in data for x in (v & 15, v >> 4))
        self.rgba = b"".join(cols[i] for i in self.index[:w * h])


# PSMT4: Seite 128x128, Block 32x16
_B4 = ((0, 2, 8, 10), (1, 3, 9, 11), (4, 6, 12, 14), (5, 7, 13, 15), (16, 18, 24, 26), (17, 19, 25, 27), (20, 22, 28, 30), (21, 23, 29, 31))
_W = [[(y // 2) * 16 + (y & 1) * 2 + (x // 2) * 4 + (x & 1) for x in range(8)] for y in range(8)]


def t4(x, y, bw):
    page = (y // 128) * max(1, bw // 2) + x // 128
    block = _B4[y % 128 // 16][x % 128 // 32]
    bx, by = x % 32, y % 16
    # Spalten zu 32x4 Punkten: wie T8 (16x4), je Byte zwei Punkte
    col, ly = by // 4, by % 4
    wx, hi = bx % 8, bx // 8
    shift = 4 if ((ly >> 1) ^ (col & 1)) & 1 else 0
    wx = (wx + shift) & 7
    word = _W[(ly & 1) + col * 2][wx]
    return ((page * 2048 + block * 64 + word) * 8) + hi * 2 + (ly >> 1)


class Seq:
    def __init__(self, d, at=0):
        assert d[at:at + 4] == b"SEQD"
        (self.np, p, self.ng, g, self.ns, s, self.na, a, self.nc, c) = U("<10I", d, at + 8)
        self.parts = [U("<I4i2f4I", d, at + p + 44 * i) for i in range(self.np)]
        self.groups = [U("<4iI", d, at + g + 20 * i) for i in range(self.ng)]
        self.sprites = [U("<2H", d, at + s + 4 * i) for i in range(self.ns)]
        self.anims = [U("<II2i8i16f4f2H3I", d, at + a + 144 * i) for i in range(self.na)]
        self.clips = [U("<4H2I5i", d, at + c + 36 * i) for i in range(self.nc)]

    def frames(self, clip):
        f, n, _, _, _, end = self.clips[clip][:6]
        last = 0
        for a in self.anims[f:f + n]:
            if last < a[3]:
                last = a[3] - (a[0] >> 15 & 1)
        return (min(last, end) if end else last) + 1

    def quads(self, clip, frame):
        """[(Mischung, [(x, y, u, v, rgba)]*4)]; Ecken: links oben, rechts oben, links unten, rechts unten"""
        f, n = self.clips[clip][:2]
        anims, out = self.anims[f:f + n], []
        move = any(not a[0] >> 4 & 1 or not a[0] >> 12 & 1 for a in anims)
        for a in anims:
            fl, spr, t0, t1 = a[:4]
            if frame < t0 or frame > t1 or (frame == t1 and fl >> 15 & 1):
                continue
            t = 1.0 if t1 == t0 else (frame - t0) / (t1 - t0)
            curve = a[24:28]
            if not fl & 1:
                r = 1 - t
                t = 1 - (3 * r * t * t * (1 - curve[3]) + r * r * r + 3 * r * r * t * (1 - curve[1]))
            mi = lambda k: a[k] + int((a[k + 1] - a[k]) * t)
            mf = lambda k: a[k] + (a[k + 1] - a[k]) * t
            rx, ry, rz = (0, 0, 0) if fl >> 5 & 1 else (mf(12), mf(14), mf(16))
            sx = sy = 1.0
            if not fl >> 6 & 1:
                sx, sy = mf(18) * mf(20), mf(18) * mf(22)
            x0, y0 = (mi(4), mi(6)) if move else (a[4], a[6])
            if move and not fl >> 4 & 1:
                w = math.cos if fl >> 3 & 1 else math.sin
                x0 += int(mf(28) * w(math.pi * t * a[32])); y0 += int(mf(30) * w(math.pi * t * a[33]))
            ox, oy = (0, 0) if fl >> 14 & 1 else (mi(8), mi(10))
            cz, sz, cy, sy_, cx, sx_ = math.cos(rz), math.sin(rz), math.cos(ry), math.sin(ry), math.cos(rx), math.sin(rx)
            m = (cy * cz, sx_ * sy_ * cz + cx * sz, -cy * sz, cx * cz - sx_ * sy_ * sz)
            c0, c1 = a[35], a[36]
            tint = []
            for k in range(4):
                v = c0 >> 8 * k & 255
                if fl >> 10 & 1: v = 128
                elif not fl >> 7 & 1: v += int(((c1 >> 8 * k & 255) - v) * t)
                tint.append(v)
            first, count = self.sprites[spr]
            for g in self.groups[first:first + count]:
                p = self.parts[g[4]]
                q = []
                for v in range(4):
                    x, y = g[2] if v & 1 else g[0], g[3] if v & 2 else g[1]
                    x, y = (x + ox) * sx, (y + oy) * sy
                    col = tuple(min(255, ((p[7 + v] >> 8 * k & 255) * tint[k] >> 7)) for k in range(4))
                    q.append((x0 + x * m[0] + y * m[1], y0 + x * m[2] + y * m[3], p[3] if v & 1 else p[1], p[4] if v & 2 else p[2], col))
                out.append((a[34], q))
        return out


def png(path, w, h, rgb):
    c = lambda t, b: struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b))
    raw = b"".join(b"\0" + bytes(rgb[y * w * 3:(y + 1) * w * 3]) for y in range(h))
    Path(path).write_bytes(b"\x89PNG\r\n\x1a\n" + c(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + c(b"IDAT", zlib.compress(raw)) + c(b"IEND", b""))


class Canvas:
    def __init__(self, w, h, back=(70, 70, 80)):
        self.w, self.h, self.p = w, h, bytearray(bytes(back) * (w * h))

    def image(self, im, x0, y0, z=1):
        for y in range(im.h * z):
            for x in range(im.w * z):
                self.mix(x0 + x, y0 + y, im.rgba[(y // z * im.w + x // z) * 4:][:4], 0)

    def mix(self, x, y, c, blend):
        if 0 <= x < self.w and 0 <= y < self.h and c[3]:
            at = (y * self.w + x) * 3; a = min(c[3], 255)
            for k in range(3):
                o = self.p[at + k]
                self.p[at + k] = min(255, o + c[k] * a // 255) if blend == 1 else max(0, o - c[k] * a // 255) if blend == 2 else (o * (255 - a) + c[k] * a) // 255

    def quad(self, im, q, blend, zoom=1.0, dx=0.0, dy=0.0):
        p = [(v[0] * zoom + dx, v[1] * zoom + dy) for v in q]
        ex, ey = (p[1][0] - p[0][0], p[1][1] - p[0][1]), (p[2][0] - p[0][0], p[2][1] - p[0][1])
        det = ex[0] * ey[1] - ex[1] * ey[0]
        if abs(det) < 1e-6:
            return
        xs, ys = [v[0] for v in p], [v[1] for v in p]
        for y in range(max(0, int(min(ys))), min(self.h, int(max(ys)) + 1)):
            for x in range(max(0, int(min(xs))), min(self.w, int(max(xs)) + 1)):
                rx, ry = x + .5 - p[0][0], y + .5 - p[0][1]
                s, t = (rx * ey[1] - ry * ey[0]) / det, (ex[0] * ry - ex[1] * rx) / det
                if 0 <= s < 1 and 0 <= t < 1:
                    u = int(q[0][2] + (q[1][2] - q[0][2]) * s) % im.w; v = int(q[0][3] + (q[2][3] - q[0][3]) * t) % im.h
                    c = im.rgba[(v * im.w + u) * 4:][:4]
                    if c[3]:
                        w = ((1 - s) * (1 - t), s * (1 - t), (1 - s) * t, s * t)
                        f = [sum(q[k][4][j] * w[k] for k in range(4)) for j in range(4)]
                        self.mix(x, y, [min(255, int(c[j] * f[j] / 128)) for j in range(4)], blend)

    def save(self, path):
        png(path, self.w, self.h, self.p)


def sheet(path, im, seq, clips, cell=(200, 110), cols=6, zoom=None, frame=None):
    """Uebersicht: jede Folge (letztes Bild) in ein Feld eingepasst"""
    c = Canvas(cell[0] * cols, cell[1] * -(-len(clips) // cols))
    for i, n in enumerate(clips):
        qs = seq.quads(n, seq.frames(n) - 1 if frame is None else frame)
        if not qs:
            continue
        xs, ys = [v[0] for _, q in qs for v in q], [v[1] for _, q in qs for v in q]
        z = zoom or min(2, (cell[0] - 6) / max(1, max(xs) - min(xs)), (cell[1] - 6) / max(1, max(ys) - min(ys)))
        ox, oy = i % cols * cell[0] + 3, i // cols * cell[1] + 3
        for b, q in qs:
            c.quad(im, q, b, z, ox - min(xs) * z, oy - min(ys) * z)
        print(n, "Bilder", seq.frames(n), "Lage", round(min(xs)), round(min(ys)), round(max(xs)), round(max(ys)), len(qs))
    c.save(path)


if __name__ == "__main__":
    d = Path("build/kh2ui/field2d_jp_zz0field.2dd").read_bytes()
    e = Path("build/kh2ui/field2d_jp_zz0command.2dd").read_bytes()
    m = Path("build/kh2ui/menu_fm_camp.2ld").read_bytes()
    a, b = Image(part(d, 24, "gaug")), Image(part(e, 24, "comw"))
    z = part(m, 29, "camp"); camp = Image(z[U("<I", z, 16)[0]:]); fiel = Image(part(d, 24, "fiel"))
    c = Canvas(1040, 540); c.image(a, 0, 0); c.image(camp, 260, 0); c.image(fiel, 520, 0); c.image(b, 0, 270); c.save("build/ui_atlas.png")
