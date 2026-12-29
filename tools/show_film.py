"""Filmbilder (bilder/film*.565, 240x400 RGB565 gedreht) nebeneinander: python tools/show_film.py ziel.png <datei>..."""
import array, struct, sys, zlib
files = sys.argv[2:]; W, H = 404 * len(files), 240; img = bytearray(W * H * 3)
for k, f in enumerate(files):
    d = array.array("H", open(f, "rb").read())
    for y in range(240):
        line = d[239 - y:96000:240]; a = (y * W + k * 404) * 3; out = bytearray(1200)
        out[0::3] = bytes((c >> 8) & 0xf8 for c in line); out[1::3] = bytes((c >> 3) & 0xfc for c in line); out[2::3] = bytes((c << 3) & 0xf8 for c in line)
        img[a:a + 1200] = out
raw = b"".join(b"\0" + img[y * W * 3:(y + 1) * W * 3] for y in range(H))
c = lambda t, b: struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b))
open(sys.argv[1], "wb").write(b"\x89PNG\r\n\x1a\n" + c(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0)) + c(b"IDAT", zlib.compress(raw)) + c(b"IEND", b""))
