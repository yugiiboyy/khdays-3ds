"""Ausschnitt des oberen Bildes vergroessert: python tools/zoom.py ziel.png x y breite hoehe [faktor] [n-tes Rohbild von hinten]"""
import os
import array, glob, struct, sys, zlib
f = sorted(glob.glob(os.environ.get("AZAHAR", os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../azahar")).replace("\\", "/") + "/app/*/user/sdmc/3ds/khdays/bilder/*.raw"))[-int(sys.argv[7]) if len(sys.argv) > 7 else -1]
x0, y0, w, h = map(int, sys.argv[2:6]); k = int(sys.argv[6]) if len(sys.argv) > 6 else 4
d = array.array("H", open(f, "rb").read()); raw = b""
for y in range(y0, y0 + h):
    line = b"".join(bytes(((c >> 8) & 0xf8, (c >> 3) & 0xfc, (c << 3) & 0xf8)) * k for c in (d[x * 240 + 239 - y] for x in range(x0, x0 + w)))
    raw += (b"\0" + line) * k
c = lambda t, b: struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b))
open(sys.argv[1], "wb").write(b"\x89PNG\r\n\x1a\n" + c(b"IHDR", struct.pack(">IIBBBBB", w * k, h * k, 8, 2, 0, 0, 0)) + c(b"IDAT", zlib.compress(raw)) + c(b"IEND", b""))
