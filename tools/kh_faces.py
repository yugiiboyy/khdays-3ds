"""Koepfe der spielbaren Figuren fuer den Ring der Lebensleiste, aus der eigenen Kopie von Days nach kh2/koepfe.bin.
python tools/kh_faces.py <days.nds> <.../khdays/kh2>...
koepfe.bin: "KHF1", Zahl, Breite, Hoehe (u32); je Kopf u32 Nummer der Figur (data_02042a70) und RGBA8 (Zeilen von oben).
Die Bilder der Gespraeche (UI/btl/face.p2, 120 x 120) stehen vor einer grauen Raute ueber einem roten Balken: beides kommt weg,
unten schliesst der Kreis des Rings ab. Sora, Donald und Goofy haben dort keins, sie bekommen das aus dem Menue (UI/cm/cm.p2)."""
import struct, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "khdays-port/tools"))
from decompress_data import decompress_nitro  # noqa: E402
from kh2_ui import Rom  # noqa: E402

TALK = {1: 11, 2: 164, 3: 142, 4: 158, 6: 31, 7: 79, 8: 82, 9: 87, 10: 91, 11: 26, 12: 155, 13: 161, 14: 168, 15: 176, 16: 99}
MENU = {5: 57, 17: 59, 18: 60}
W, H, CX, CY, R = 72, 84, 36, 51.7, 30.5  # Ausschnitt; Mitte und Radius des Rings darin


def entry(d, i):
    start = struct.unpack_from("<I", d, 12)[0]
    a, b = struct.unpack_from("<2H", d, 16 + 2 * i)
    return decompress_nitro(d[start + 512 * a:start + 512 * b])[1]


def picture(u):
    p, c = u.find(b"TTLP"), u.find(b"RAHC")
    n, o = struct.unpack_from("<2I", u, p + 16)
    pal = struct.unpack_from("<256H", u, p + 8 + o)
    h, w = struct.unpack_from("<HH", u, c + 8)
    o = struct.unpack_from("<I", u, c + 28)[0]
    t = u[c + 8 + o:]
    return w * 8, h * 8, [[t[((y // 8) * w + x // 8) * 64 + (y & 7) * 8 + (x & 7)] for x in range(w * 8)] for y in range(h * 8)], \
        [(v & 31, v >> 5 & 31, v >> 10 & 31) for v in pal]


def talk(u):
    w, h, px, pal = picture(u)
    inside = lambda x, y: 16 * (x - 57) + 11 * (y - 80) > -20 and 31 * (x - 84) - 34 * (y - 42) < 60  # rechts der linken, unter der rechten Kante
    shade = lambda c: max(c) - min(c) <= 1 and 15 <= min(c) <= 21
    # eine Flaeche der Raute ist glatt: der Punkt und seine Nachbarn haben fast dieselbe Farbe (Haare nicht)
    def grey(x, y):
        c = pal[px[y][x]]
        if not shade(c) or not inside(x, y):
            return False
        near = [pal[px[y + j][x + i]] for i, j in ((1, 0), (-1, 0), (0, 1), (0, -1)) if 0 <= x + i < w and 0 <= y + j < h]
        return sum(shade(n) and abs(n[1] - c[1]) <= 1 for n in near) >= 2
    back = [[y < 105 and grey(x, y) for x in range(w)] for y in range(h)]
    around = lambda x, y, r, what: any(what(x + i, y + j) for j in range(-r, r + 1) for i in range(-r, r + 1) if 0 <= x + i < w and 0 <= y + j < 105)
    gone = [[px[y][x] == 0 or y >= 105 for x in range(w)] for y in range(h)]
    todo = [(x, y) for y in range(h) for x in range(w) if gone[y][x]]
    while todo:
        x, y = todo.pop()
        for a, b in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
            if 0 <= a < w and 0 <= b < 105 and not gone[b][a]:
                c = pal[px[b][a]]
                # der schwarze Strich liegt zwischen Blau und Grau; im Haar fehlt eins von beiden
                line = max(c) <= 14 and around(a, b, 3, lambda i, j: px[j][i] == 0) and around(a, b, 3, lambda i, j: back[j][i])
                if back[b][a] or line:
                    gone[b][a] = True
                    todo.append((a, b))
    return [[None if gone[y + 22][x + 48] else pal[px[y + 22][x + 48]] for x in range(W)] for y in range(H)]


def menu(u):
    w, h, px, pal = picture(u)
    out = [[None] * W for _ in range(H)]
    for y in range(H):
        for x in range(W):
            if (x - CX) ** 2 + (y - CY) ** 2 <= R * R:
                a, b = int((x - CX) * 0.92 + 30), int((y - CY) * 0.92 + 28)
                if 0 <= a < 60 and 0 <= b < h:
                    out[y][x] = pal[px[b][a]]
    return out


def finish(a):
    for y in range(H):
        for x in range(W):
            if y > CY and (x - CX) ** 2 + (y - CY) ** 2 > R * R:
                a[y][x] = None
    o = bytearray()
    for y in range(H):  # der Rand wird weich, durchsichtige Punkte nehmen die Farbe ihrer Nachbarn an
        for x in range(W):
            near = [(a[y + j][x + i], (2 - abs(i)) * (2 - abs(j))) for j in (-1, 0, 1) for i in (-1, 0, 1) if 0 <= x + i < W and 0 <= y + j < H]
            cover = sum(k for c, k in near if c) / 16
            c = a[y][x]
            if c is None:
                m = sum(k for c, k in near if c)
                c = tuple(sum(c[n] * k for c, k in near if c) / m for n in range(3)) if m else (0, 0, 0)
            o += bytes(round(v * 255 / 31) for v in c) + bytes((round(255 * max(0, min(1, cover * 1.6 - 0.5))),))
    return bytes(o)


def main():
    rom = Rom(sys.argv[1])
    face, cm = rom.get("UI/btl/face.p2"), rom.get("UI/cm/cm.p2")
    heads = {n: finish(talk(entry(face, i))) for n, i in TALK.items()} | {n: finish(menu(entry(cm, i))) for n, i in MENU.items()}
    out = b"KHF1" + struct.pack("<3I", len(heads), W, H) + b"".join(struct.pack("<I", n) + heads[n] for n in sorted(heads))
    for folder in sys.argv[2:]:
        Path(folder, "koepfe.bin").write_bytes(out)
    print(len(heads), "Koepfe,", len(out), "Byte")


if __name__ == "__main__":
    main()
