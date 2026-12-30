"""Untertitel der HD-Szenen aus der eigenen PC-Fassung (Image/Mare.hed), fuer source/video.c.
python tools/subtitles.py <Mare.hed> <.../khdays/video>   Formate und Vorgehen: docs/HD_SCREENS.md in khdays-port (MIT)."""
import re, struct, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import language  # noqa: E402
import scene_videos  # noqa: E402
from hed import Package  # noqa: E402

SPACE, WIDE, BOTTOM, PITCH = 14, 388, 230, 15  # Schriftpunkte je Leerzeichen; Bildpunkte auf dem 3DS (halbe Schriftgroesse)
mare, target = Package(sys.argv[1]), Path(sys.argv[2])

words = {}
for table in ("000", "050", "100", "300", "800"):
    b = mare.get(f"{language.MARE}/message/{language.LANG}/event/hd/bin/cthd{table}.ctd")
    count, at = struct.unpack_from("<H", b, 0x0E)[0], struct.unpack_from("<I", b, 0x10)[0]
    for i in range(count):
        mid, group, text, _ = struct.unpack_from("<4H", b, at + 8 * i)
        end = text
        while b[end:end + 2] not in (b"\0\0", b""):
            end += 2
        words[group, mid] = "".join(c for c in b[text:end].decode("utf-16-le") if not 0xE000 <= ord(c) <= 0xF8FF)

cod, tm2 = mare.get(language.MARE + "/font/eventfont.cod"), mare.get(language.MARE + "/font/eventfont.tm2")
glyphs = {chr(c): (x, y, w) for c, x, y, _, w in struct.iter_unpack("<HHHBB", cod[:len(cod) // 8 * 8])}
_, _, isize, hsize, _, _, _, ctype, itype, PW, _ = struct.unpack_from("<IIIHHBBBBHH", tm2, 16)
assert itype == 5
pixels, clut = 16 + hsize, 16 + hsize + isize
order = [i if ctype & 0x80 else (i & 0xE7) | (i & 0x10) >> 1 | (i & 8) << 1 for i in range(256)]
grey = [min(255, 2 * tm2[clut + 4 * o + 1]) for o in order]
alpha = [min(255, 2 * tm2[clut + 4 * o + 3]) for o in order]
missing = set()


def width(text):
    return sum(SPACE if c == " " else glyphs[c][2] if c in glyphs else 0 for c in text) // 2 + 3


def rows(text):
    lines = [r.strip() for r in text.replace("\r", "").split("\n") if r.strip()]
    if all(width(r) <= WIDE for r in lines):
        return lines
    parts = " ".join(lines).split()
    for n in range(2, 6):  # moeglichst wenige, etwa gleich lange Zeilen
        for limit in range(width(" ".join(parts)) // n, WIDE + 1, 4):
            out = [""]
            for p in parts:
                more = (out[-1] + " " + p).strip()
                if width(more) <= limit or not out[-1]:
                    out[-1] = more
                else:
                    out.append(p)
            if len(out) <= n and all(width(r) <= WIDE for r in out):
                return out
    raise ValueError("Zeile zu lang")


def draw(lines):
    """Block als Spalten von unten nach oben wie der Bildspeicher, je Punkt Helligkeit << 4 | Deckung"""
    w, h = max(map(width, lines)), PITCH * (len(lines) - 1) + 16
    lum, cover = [[0] * h for _ in range(w)], [[0] * h for _ in range(w)]
    for n, line in enumerate(lines):
        x = w - width(line) & ~1  # in Schriftpunkten: mittig
        for c in line:
            if c == " ":
                x += SPACE
                continue
            if c not in glyphs:
                missing.add(c)
                continue
            gx, gy, gw = glyphs[c]
            for i in range(gw + 1):  # der Rand reicht einen Punkt ueber die Breite
                for j in range(32):
                    p = tm2[pixels + (gy + j) * PW + gx + i]
                    a = alpha[p]
                    if a and (i < gw or grey[p] < 64):
                        X, Y = (x + i) // 2, n * PITCH + j // 2
                        if X < w:
                            cover[X][Y] += a
                            lum[X][Y] += a * grey[p]
            x += gw
    out = bytearray()
    for X in range(w):
        for Y in reversed(range(h)):
            a = min(1020, cover[X][Y])
            out.append((lum[X][Y] // max(1, cover[X][Y]) >> 4) << 4 | a * 15 // 1020)
    return w, h, bytes(out)


def schedule(movie):
    b = mare.get(f"{language.MARE}/event/{language.LANG}/hd/hd{movie}/hd{movie}.exia2")
    out = []
    for kind in ("MOVIE", "ANIM") if b else ():
        for cat in re.findall(rb'<SCHEDULE_CATEGORY type = "SCHEDULE_CATEGORY_TEXT_%s">(.*?)</SCHEDULE_CATEGORY>' % kind.encode(), b, re.S):
            if b'Language="' + language.EVENT + b'"' in cat:
                for data in re.findall(rb"<DATA ([^>]*)/>", cat):
                    a = dict(re.findall(rb'(\w+)="([^"]*)"', data))
                    if b"TextID" in a:
                        out.append((int(a[b"FrameStart"]), int(a[b"FrameEnd"]), int(a[b"TextID"], 16)))
                break
    return sorted(out)


stems = {}
for key, to in scene_videos.entries():
    if to[0] not in ("off", "skip"):
        stems[key[3:] if key.startswith("mv#") else key.replace("#", "_")] = to[0]
made = lines_made = lost = 0
rates = set()
for khv in sorted(target.glob("*.khv")):
    head = struct.unpack("<8I", khv.open("rb").read(32))
    stem, _, part = stems.get(khv.stem, "hd" + khv.stem).partition("[")
    movie = {"843": "844"}.get(stem[2:], stem[2:])
    fps = head[4] / head[5]
    rates.add(round(fps, 3))
    base = 30000 / 1001 if abs(fps * 1001 / 1000 % 1) < 1e-6 or fps in (30000 / 1001,) else 30.0
    start = float((part.rstrip("]").split(":")[0] if part else "") or 0) * fps
    table, data = [], bytearray()
    for first, end, tid in schedule(movie):
        a, b = round(first * fps / base - start), round(end * fps / base - start)
        text = words.get((tid >> 16, tid & 0xFFFF))
        if b <= 0 or a >= head[3]:
            continue
        if not text or not text.strip():
            lost += 1
            continue
        w, h, px = draw(rows(text))
        table.append((max(0, a), b, (400 - w) // 2, BOTTOM - h, w, h, len(data)))
        data += px
    sub = khv.with_suffix(".sub")
    if table:
        sub.write_bytes(struct.pack("<4sI", b"KHU1", len(table)) + b"".join(struct.pack("<IIHHHHI", *t) for t in table) + data)
        made += 1
        lines_made += len(table)
print(f"{made} von {len(list(target.glob('*.khv')))} Videos mit {lines_made} Untertiteln, {lost} ohne Text, "
      f"Bildraten {sorted(rates)}, fehlende Zeichen: {sorted(map(hex, map(ord, missing)))}")
