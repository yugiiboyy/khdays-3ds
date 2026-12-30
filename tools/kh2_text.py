"""Die Schrift aus kh2_first der eigenen PC-Fassung in Bildschirmgroesse fuer source/hdtext.c.
python tools/kh2_text.py <days.nds> <Ordner der KH2-Schrift> <ffmpeg> <.../khdays/kh2>...
text.bin: "KHT1", je Groesse (Schrift 8 und 10) u32 Zahl und je Zeichen u16 Code, s8 links (1/16), s8 oben, u8 Breite, u8 Hoehe, u16 Vorschub (1/16),
u32 Stelle; dahinter die Deckung 0 bis 15, ein Byte je Punkt. 1 DS-Punkt = 1,25 Bildpunkte.
Zeichenbelegung: tools/hd/kh2_fonts.py aus khdays-port (MIT)."""
import ast, struct, subprocess, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import language  # noqa: E402
import skel  # noqa: E402
from kh2_seq import part  # noqa: E402

nds, src, ff = Path(sys.argv[1]).read_bytes(), Path(sys.argv[2]), sys.argv[3]
tree = ast.parse((Path(__file__).resolve().parents[2] / "khdays-port/tools/hd/kh2_fonts.py").read_text(encoding="utf-8"))
code = {"struct": struct}
exec(compile(ast.Module([n for n in tree.body if isinstance(n, ast.FunctionDef) and n.name in ("international_map", "nftr_map", "unpack", "span")], []),
             "kh2_fonts", "exec"), code)
slots = code["international_map"]()
info = (src / f"original/msg/{language.KH2}/fontinfo.bar").read_bytes()
SHEETS = {"sys": (36, 48, 28, 0), "evt": (48, 64, 21, 1)}


def sheet(name):
    raw = subprocess.run([ff, "-v", "error", "-i", src / f"remastered/msg/{language.KH2}/fontimage.bar/{language.KH2.upper()}_fontimage_bar{SHEETS[name][3]}.png", "-f", "rawvideo",
                          "-pix_fmt", "rgba", "-"], capture_output=True, check=True).stdout
    # evt hat einen schwarzen Rand: nur das helle Innere zaehlt
    return [raw[i + 3] if name == "sys" else min(255, raw[i] * 2) * raw[i + 3] // 255 for i in range(0, len(raw), 4)]


def make(stem, name):
    d = next(b for n, b in skel.nds_files(nds) if n == f"text/{stem}.nftr")
    cg, wd = struct.unpack_from("<2I", d, 32)
    w, h, size = struct.unpack_from("<BBH", d, cg)
    codes = code["nftr_map"](d)
    cw, ch, cols, _ = SHEETS[name]
    px, adv = sheet(name), part(info, 2, name)
    at = lambda s, x, y: px[(s // cols * ch + y) * 1024 + s % cols * cw + x] if 0 <= x < cw and 0 <= y < ch else 0
    bit = lambda g, x, y: d[cg + 8 + g * size + (y * w + x) // 8] >> (7 - (y * w + x) % 8) & 1
    e = [y for y in range(h) if any(bit(codes[69], x, y) for x in range(w))]
    k = [y for y in range(ch) if any(at(slots[69], x, y) > 128 for x in range(cw))]
    cap = round((e[-1] + 1 - e[0]) * 1.25)
    top, step = round((e[-1] + 1) * 1.25) - cap, (k[-1] + 1 - k[0]) / cap
    out = []
    for c, g in sorted(codes.items()):
        if c not in slots or c in (0xFF2C, 0xFF42) or c <= 32 or not (c < 0x180 or 0x2010 <= c <= 0x2026):
            continue
        s = slots[c]
        ink = [x for x in range(cw) if any(at(s, x, y) > 60 for y in range(ch))]
        if not ink:
            continue
        room = d[wd + 8 + 3 * g + 2] * 1.25  # Vorschub in Days
        wide = (ink[-1] + 1 - ink[0]) / step
        sx = step * max(1.0, wide / max(1.0, room - 0.6))
        W = int((ink[-1] + 1 - ink[0]) / sx + 0.999)
        # Vorschub wie in KH2, aber nie breiter als in Days, damit jede Zeile in ihr Feld passt
        real = wide * step / sx
        step16 = min(255, round(16 * min(room, max(real + 0.9, adv[s] * 2 / sx))))
        left = max(0, round((step16 - 16 * real) / 2))
        rows = []
        for y in range(-top - 3, round(h * 1.25) + 3 - top):  # Zeile der Vorlage: k[0] + y * step; Umlautpunkte ragen ueber die Zelle
            r = []
            for x in range(W):
                x0, y0, n = ink[0] + x * sx, k[0] + y * step, 6
                r.append(round(15 * (sum(at(s, int(x0 + (i + .5) * sx / n), int(y0 + (j + .5) * step / n)) if y0 + (j + .5) * step / n >= 0 else 0
                                   for i in range(n) for j in range(n)) / (n * n * 255)) ** 0.75))  # etwas kraeftiger
            rows.append(r)
        used = [i for i, r in enumerate(rows) if any(r)]
        rows = rows[used[0]:used[-1] + 1]
        out.append((c, left, used[0] - 3, W, len(rows), bytes(v for r in rows for v in r), step16))
    print(stem, len(out), "Zeichen, Grossbuchstaben", cap, "Punkte hoch")
    return out


sets, heads, data = [make("font_eu_08", "sys"), make("font_eu_10", "evt")], b"KHT1", b""
for s in sets:
    heads += struct.pack("<I", len(s))
    for c, left, top, w, h, p, step16 in s:
        heads += struct.pack("<HbbBBHI", c, left, top, w, h, step16, len(data))
        data += p
for to in sys.argv[4:]:
    Path(to, "text.bin").write_bytes(heads + data)
print(len(heads + data) >> 10, "KB")
