"""Titelbild in HD aus der eigenen PC-Fassung (Image/Mare.hed) nach kh2/titel.bin, fuer source/title.c.
python tools/title_hd.py <Mare.hed> <ffmpeg> <.../khdays/kh2>...
titel.bin: "KHB1", dann zwei Texturen BGR8, schon in der Reihenfolge des Grafikchips: oben 1024x256 (Bild 800x240), unten 512x256 (320x240), dann das untere
noch einmal mit 256x192 Punkten BGR555: das scheint durch die halb durchsichtigen Knoepfe des Spiels."""
import subprocess, sys, tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import language  # noqa: E402
import l2d  # noqa: E402
from hed import Package  # noqa: E402

package, ffmpeg, targets = Package(sys.argv[1]), sys.argv[2], sys.argv[3:]
w, h, sheet = list(l2d.textures(package.get(language.MARE + "/l2d/days_theatre.l2d")))[2]
LOGO, ART = (0, 0, 872, 632), (1056, 4, 982, 1001)  # x, y, Breite, Hoehe im Blatt
SCALE = 0.3075  # Bildpunkte des 3DS je Punkt des Blatts; oben und unten gleich, damit das Bild weitergeht
LEFT, SPLIT = 28, 219  # linker Rand des Bildes unten; ab dieser Zeile liegt es auf dem unteren Bildschirm

SHARP = "format=gbrp,unsharp=3:3:0.9:3:3:0.9,format=rgb24"  # beim starken Verkleinern gehen feine Linien verloren
SOFT = ",geq=r='r(X,Y)':g='g(X,Y)':b='b(X,Y)':a='alpha(X,Y)*min(1,Y/34)'"  # der obere Rand laeuft ins Weiss aus


def tiled(px, w, h, tw, th):
    """Zeilen RGB -> Kacheln BGR; die Textur steht fuer den Grafikchip auf dem Kopf"""
    out = bytearray(b"\xff" * (tw * th * 3))
    for y in range(h):
        for x in range(w):
            m = (x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3
            at = ((y & ~7) * tw + (x & ~7) * 8 + m) * 3
            out[at:at + 3] = px[(y * w + x) * 3:(y * w + x) * 3 + 3][::-1]
    return out


with tempfile.TemporaryDirectory() as folder:
    png = folder + "/blatt.png"
    l2d.png(png, w, h, sheet)

    def picture(width, height, parts, last_step=""):
        chain, last = f"color=white:s={width}x{height},format=rgb24[b0]", "b0"
        for i, ((x, y, pw, ph), (tw, th), (at, top), more) in enumerate(parts):
            chain += (f";[0:v]format=rgba,crop={pw}:{ph}:{x}:{y},premultiply=inplace=1,scale={tw}:{th}:flags=lanczos,unpremultiply=inplace=1{more}[p{i}]"
                      f";[{last}][p{i}]overlay={at}:{top}:format=rgb[b{i + 1}]")
            last = f"b{i + 1}"
        if last_step:
            chain, last = chain + f";[{last}]{last_step}[fertig]", "fertig"
        raw = subprocess.run([ffmpeg, "-v", "error", "-i", png, "-filter_complex", chain, "-map", f"[{last}]", "-frames:v", "1",
                              "-pix_fmt", "rgb24", "-f", "rawvideo", "-"], capture_output=True, check=True).stdout
        assert len(raw) == width * height * 3
        return raw

    x, y, pw, ph = ART
    art = (round(pw * SCALE), round((ph - SPLIT) * SCALE))
    high = round(SPLIT * SCALE)
    # oben doppelte Breite: der Bildschirm zeigt 800 Punkte
    above = picture(800, 240, [((x, 0, pw, SPLIT), (2 * art[0], high), (800 - 2 * art[0], 240 - high), SOFT), (LOGO, (596, 217), (102, 1), "")])
    below = picture(320, 240, [((x, SPLIT, pw, ph - SPLIT), art, (LEFT, 0), "")], SHARP)
    small = subprocess.run([ffmpeg, "-v", "error", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", "320x240", "-i", "-", "-vf", "scale=256:192:flags=lanczos",
                            "-pix_fmt", "rgb24", "-f", "rawvideo", "-"], input=below, capture_output=True, check=True).stdout
    small = b"".join(((small[i] >> 3) | (small[i + 1] >> 3) << 5 | (small[i + 2] >> 3) << 10).to_bytes(2, "little") for i in range(0, len(small), 3))
data = b"KHB1" + tiled(above, 800, 240, 1024, 256) + tiled(below, 320, 240, 512, 256) + small
for t in targets:
    Path(t, "titel.bin").write_bytes(data)
for name, pw, ph, px in (("oben", 800, 240, above), ("unten", 320, 240, below)):
    rgba = bytearray(b"\xff" * (pw * ph * 4))
    for k in range(3):
        rgba[k::4] = px[k::3]
    preview = Path("build/titel_hd")  # nur zum Ansehen
    preview.mkdir(parents=True, exist_ok=True)
    l2d.png(preview / f"{name}.png", pw, ph, rgba)
print("titel.bin", len(data))
