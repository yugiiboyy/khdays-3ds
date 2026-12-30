"""KH2s Kommandomenue, Lebensleiste, Portraet und Menueteile aus der eigenen ISO nach kh2/ui.bin.
python tools/kh2_ui.py <iso> <days.nds> <Ordner der KH2-Schrift> <ffmpeg> <.../khdays/kh2>...
ui.bin: "KHU1", Zahl der Bilder, Zahl der Folgen; je Bild u16 Breite, Hoehe und RGBA8 (Zeilen von oben);
je Folge u16 Kennung, Bilder, Ruecksprung, 0; je Bild s16 dx, dy, u16 Flaechen, 0; je Flaeche u8 Mischung, Bildnummer, 0, 0
und vier Ecken f32 x, y, u, v, u8 rgba (128 = 1).
Dahinter 256 Vorschuebe der KH2-Schrift in Vierteln (Bild 6, Zellen von 32 x 32) und die Zeilen von root_de.s oder root_en.s als Latin-1: Zahl, dann je
u8 Laenge und Text."""
import os, struct, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "khdays-port/tools"))
from decompress_data import decompress_nitro  # noqa: E402
from kh2_seq import U, Image, Seq, bar, part  # noqa: E402
from kh2img import Kh2  # noqa: E402
import language  # noqa: E402

FACE_WIDE = 1.57  # Bild 170 x 256, gezeigt mit 37 x 83
COMMAND = [2, 3, 10, 11, 17, 23, 24, 30, 37, 39, 40, 41, 42, 43, 48, 49, 51, 57, 58, 60, 53, 54, 56, 61, 62, 64, 65, 66] + list(range(89, 99))
GAUGE = [113, 114, 115, 117, 119, 120, 121, 122, 123, 124, 125, 126, 127, 128, 129, 132, 133, 134, 135, 137]
CAMP = [13, 22, 28, 40, 47, 93, 108, 134, 132] + list(range(51, 71))
PAUSE = [6, 7, 8, 11, 12]
SAVE = [0, 2, 8, 12, 20, 22] + list(range(28, 49)) + [68, 71, 74, 83, 85, 86, 87]  # Speichermenue
WORDS = ["KONTERSCHLAG", "KEHRTWENDE", "DUELL", "X"]


class Words:
    """Grossbuchstaben der KH2-Schrift, weiss mit Schatten; je Wort eine Zeile von 26 Punkten"""
    def __init__(self, info, image):
        self.w, self.h, px = 256, 128, bytearray(256 * 128 * 4)
        widths = part(info, 2, "sys"); sheet = part(image, 36, "sys")
        self.size = []
        for r, word in enumerate(WORDS):
            x = 1
            for c in word:
                g = ord(c) - 65 + 14  # leer, 0-9, + - x, dann A
                gx, gy = g % 28 * 18, g // 28 * 18
                for shade in (1, 0):
                    for yy in range(18):
                        for xx in range(18):
                            v = (sheet[((gy + yy) * 512 + gx + xx) // 2] >> 4 * (xx + gx & 1) & 3) * 85
                            X, Y = x + xx + shade * 2, r * 26 + yy + shade * 2
                            if v and X < 256:
                                at = (Y * 256 + X) * 4
                                px[at:at + 4] = bytes((0, 0, 0, v)) if shade else bytes((255, 255, 255, max(v, px[at + 3])))
                x += widths[g] - 1
            self.size.append(x + 2)
        for y in range(112, 128):  # eine weisse Flaeche
            px[(y * 256 + 240) * 4:(y * 256 + 256) * 4] = b"\xff" * 64
        self.rgba = bytes(px)


class Rom:
    def __init__(self, path):
        self.d = d = Path(path).read_bytes()
        self.fnt, _, self.fat, _ = struct.unpack_from("<4I", d, 0x40)
        self.names = {}
        self.walk(0xf000, "")

    def walk(self, i, path):
        d = self.d
        off, f = struct.unpack_from("<IH", d, self.fnt + (i & 0xfff) * 8)
        p = self.fnt + off
        while d[p]:
            n = d[p] & 127
            name = path + d[p + 1:p + 1 + n].decode("latin1")
            if d[p] & 128:
                self.walk(struct.unpack_from("<H", d, p + 1 + n)[0], name + "/")
                p += 3 + n
            else:
                self.names[name] = f
                f, p = f + 1, p + 1 + n

    def get(self, name):
        a, b = struct.unpack_from("<2I", self.d, self.fat + self.names[name] * 8)
        return decompress_nitro(self.d[a:b])[1] if name.endswith(".z") else self.d[a:b]


class Kh2Letters:
    """Die Menueschrift aus kh2_first der eigenen PC-Fassung (installer/collection_archive.py von khdays-port), Latin-1,
    weiss mit Schatten; Zellen von 32 x 32, zwei Punkte je Einheit, Vorschub in Viertel-Einheiten"""
    CAP = 8.0  # Hoehe der Grossbuchstaben in Einheiten

    def __init__(self, folder, ff):
        import ast, subprocess
        tree = ast.parse((Path(__file__).resolve().parents[2] / "khdays-port/tools/hd/kh2_fonts.py").read_text(encoding="utf-8"))
        code = {}
        exec(compile(ast.Module([n for n in tree.body if isinstance(n, ast.FunctionDef) and n.name == "international_map"], []), "kh2_fonts", "exec"), code)
        slots = code["international_map"]()
        raw = subprocess.run([ff, "-v", "error", "-i", folder / f"remastered/msg/{language.KH2}/fontimage.bar/{language.KH2.upper()}_fontimage_bar0.png", "-f", "rawvideo", "-pix_fmt",
                              "rgba", "-"], capture_output=True, check=True).stdout
        widths = part((folder / f"original/msg/{language.KH2}/fontinfo.bar").read_bytes(), 2, "sys")
        W, cw, ch = 1024, 36, 48
        cover = lambda s, x, y: raw[4 * (((s // 28) * ch + y) * W + (s % 28) * cw + x) + 3] if 0 <= x < cw and 0 <= y < ch else 0
        e = [y for y in range(ch) if any(cover(slots[69], x, y) > 128 for x in range(cw))]
        step = (e[-1] + 1 - e[0]) / (2 * self.CAP)  # Bildpunkte der Vorlage je Punkt hier
        self.w = self.h = 512
        px, self.advance = bytearray(512 * 512 * 4), bytearray(256)
        self.advance[32] = 14
        for c in range(33, 256):
            if c not in slots:
                continue
            s = slots[c]
            self.advance[c] = min(255, round(widths[s] * 2 / step / 2 * 4))
            a = [[0.0] * 32 for _ in range(32)]
            for y in range(30):
                for x in range(30):  # Mittel ueber die Flaeche; Oberkante der Grossbuchstaben auf Zeile 6
                    x0, y0, n = (x - 2) * step, e[0] + (y - 6) * step, 4
                    a[y][x] = sum(cover(s, int(x0 + (i + .5) * step / n), int(y0 + (j + .5) * step / n)) if x0 + (i + .5) * step / n >= 0 and y0 + (j + .5) * step / n >= 0 else 0
                                  for i in range(n) for j in range(n)) / (n * n * 255)
            for y in range(32):
                for x in range(32):
                    f, b = min(1, a[y][x]), min(1, a[y - 2][x - 2]) * 0.8 if x > 1 and y > 1 else 0
                    o = f + b * (1 - f)
                    if o > 0:
                        at = ((c // 16 * 32 + y) * 512 + c % 16 * 32 + x) * 4
                        px[at:at + 4] = bytes((round(255 * f / o),) * 3 + (round(255 * o),))
        self.rgba = bytes(px)


def lines(d):
    n, out, at = struct.unpack_from("<I", d, 4)[0], [], 8
    for _ in range(n):
        size = struct.unpack_from("<H", d, at)[0]
        out.append(d[at + 2:at + size].decode("utf-16le", "replace").replace("\0", "").encode("latin1", "replace"))
        at += size
    return out


def widen(at, factor=1.3):
    """Die Leiste der Mod ist fuer 16:9 schmal gezeichnet (Ring 68 x 88): wieder rund, von `at` aus"""
    return lambda x: at + (x - at) * factor


def frames(seq, n, tex, origin=(0, 0), wide=None):
    count, restart, loop, out = seq.frames(n), seq.clips[n][4], seq.clips[n][2], []
    for f in range(count):
        qs = seq.quads(n, f)
        dx = dy = 0
        if origin != (0, 0) and qs:
            dx, dy = qs[-1][1][3][0] - origin[0], qs[-1][1][3][1] - origin[1]
        if tex == 0 and n in (2, 3):  # die Taste heisst hier X: das Kreuz statt des Dreiecks
            qs = [(e, q) for e, q in qs if not (q[0][3] == 0 and q[0][2] == 111)]  # ohne "COMBO!"
            icon = next(q for _, q in seq.quads(66, 0) if 213 <= q[0][2] < 215)
            qs = [(e, [(*a[:2], *b[2:4], a[4]) for a, b in zip(q, icon)] if 213 <= q[0][2] < 215 and q[0][3] > 150 else q) for e, q in qs]
        if tex == 7:  # die englischen Woerter; hud.c schreibt die deutschen
            qs = [(e, q) for e, q in qs if not (n == 22 and q[0][2:4] == (1, 53) or n in (68, 74) and q[0][2] == 117)]
        if tex == 0 and n == 66:  # Zeile der Kurzbefehle: die Taste schreibt hud.c davor
            qs = [(e, q) for e, q in qs if not 213 <= q[0][2] < 215]
        b = struct.pack("<2h2H", round(dx * 16), round(dy * 16), len(qs), 0)
        for blend, q in qs:
            b += bytes((blend, tex, 0, 0))
            for x, y, u, v, c in q:
                b += struct.pack("<4f4B", wide(x - origin[0]) if wide else x - origin[0], y - origin[1], u, v, *c)
        out.append(b)
    if all(b == out[0] for b in out):
        out, restart = out[:1], 0
    return struct.pack("<3H", len(out), len(out) - 1 if loop == 1 else min(restart, len(out) - 1), 0) + b"".join(out)


def main():
    k = Kh2(sys.argv[1])
    field, command, face = k.get("field2d/jp/zz0field.2dd"), k.get("field2d/jp/zz0command.2dd"), k.get("obj/P_EX110.a.fm")
    if os.environ.get("NMC"):  # Leiste und Portraet aus der eigenen Kopie von "Nobody May Cry" (KH2FM.NEW.ISO)
        mod = Kh2(os.environ["NMC"])
        field, face = mod.get("field2d/jp/zz0field.2dd"), mod.get("obj/P_EX100.a.fm")
    camp = k.get("menu/fm/camp.2ld")
    z, lay = part(camp, 29, "camp"), part(camp, 28, "camp")
    words = Words(k.get("msg/jp/fontinfo.bar"), k.get("msg/jp/fontimage.bar"))
    images = [Image(part(command, 24, "comw")), Image(part(field, 24, "gaug")), Image(part(face, 24, "face")), words,
              Image(z[U("<I", z, 16)[0]:])]
    rom = Rom(sys.argv[2])
    letters = Kh2Letters(Path(sys.argv[3]), sys.argv[4])
    pause = k.get("menu/fm/pause.2ld")
    z, plan = part(pause, 29, "paus"), part(pause, 28, "paus")
    images += [letters, Image(z[U("<I", z, 16)[0]:])]
    wide = Path(sys.argv[3], f"original/menu/{language.KH2}/save.2ld")  # die PC-Fassung hat den Rahmen fuer breite Bildschirme
    save = wide.read_bytes() if wide.exists() else k.get("menu/fm/save.2ld")
    z, slots = part(save, 29, "save"), part(save, 28, "save")
    images.append(Image(z[U("<I", z, 16)[0]:]))
    sv = Seq(slots, slots.find(b"SEQD"))
    c, g, f, m = Seq(part(command, 25, "comw")), Seq(part(field, 25, "gaug")), Seq(part(face, 25, "face")), Seq(lay, lay.rfind(b"SEQD"))
    p = Seq(plan, plan.rfind(b"SEQD"))
    clips = [(0x100 + n, frames(c, n, 0)) for n in COMMAND]
    clips += [(0x200 + n, frames(g, n, 1, (455, 355) if n >= 132 else (0, 0),
                              widen({117: -40, 123: -44}.get(n, 0), 1.37 if n in (124, 125, 127, 129) else 1.3) if os.environ.get("NMC") and n not in (114, 120, 132) else None)) for n in GAUGE]
    clips += [(0x300 + n, frames(f, n, 2, (0, 0), widen(0, FACE_WIDE) if os.environ.get("NMC") else None)) for n in range(4)]
    clips += [(0x500 + n, frames(m, n, 4)) for n in CAMP] + [(0x600 + n, frames(p, n, 6)) for n in PAUSE]
    clips += [(0x700 + n, frames(sv, n, 7)) for n in SAVE]
    for r, w in enumerate(words.size):
        q = bytes((0, 3, 0, 0)) + b"".join(struct.pack("<4f4B", x, y, x, r * 26 + y, 128, 128, 128, 128) for x, y in ((0, 0), (w, 0), (0, 26), (w, 26)))
        clips.append((0x400 + r, struct.pack("<3H", 1, 0, 0) + struct.pack("<2h2H", w * 16, 0, 1, 0) + q))
    out = b"KHU1" + struct.pack("<2I", len(images), len(clips))
    for i in images:
        out += struct.pack("<2H", i.w, i.h) + i.rgba
    for n, b in clips:
        out += struct.pack("<H", n) + b
    text = lines(rom.get(f"UI/cm/str/root_{language.LANG}.s.z"))
    out += bytes(letters.advance) + bytes((len(text),)) + b"".join(bytes((len(t),)) + t for t in text)
    for d in sys.argv[5:]:
        Path(d, "ui.bin").write_bytes(out)
    print(len(clips), "Folgen,", len(out) >> 10, "KB")


if __name__ == "__main__":
    main()
