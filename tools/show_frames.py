"""Fuegt die Rohbilder aus sdmc:/3ds/khdays/bilder zu einem PNG zusammen: python tools/show_frames.py ziel.png [anzahl] [ab-bild]
Ein Rohbild: oben 240x400, unten 240x320 Punkte RGB565, gedreht wie im Bildspeicher des 3DS."""
import glob, os, struct, sys, zlib
import array
src = os.environ.get("AZAHAR", os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../azahar")).replace("\\", "/") + "/" + {"": "app/azahar-windows-msvc-2127.1.1", "3": "app3/azahar"}.get(os.environ.get("ZWEI", ""), "app2/azahar") + "/user/sdmc/3ds/khdays/bilder"
files = sorted(glob.glob(src + "/*.raw")); n = int(sys.argv[2]) if len(sys.argv) > 2 else 12
if len(sys.argv) > 3: files = [f for f in files if int(os.path.basename(f)[:-4]) >= int(sys.argv[3])]
files = [f for f in files if os.path.getsize(f) == 240 * 720 * 2]
if len(files) > n: files = [files[i * (len(files) - 1) // max(n - 1, 1)] for i in range(n)]
print([os.path.basename(f) for f in files]); cols = min(4, len(files)); rows = -(-len(files) // cols)
W, H = cols * 404, rows * 486; img = bytearray(b"\x40" * (W * H * 3))
for k, f in enumerate(files):
    d = array.array("H", open(f, "rb").read()); x0, y0 = k % cols * 404, k // cols * 486
    for part, (w, at, dx, dy) in enumerate(((400, 0, 0, 0), (320, 96000, 40, 240))):
        for y in range(240):
            line = d[at + 239 - y: at + w * 240: 240]
            a = ((y0 + dy + y) * W + x0 + dx) * 3
            out = bytearray(w * 3)
            out[0::3] = bytes((c >> 8) & 0xf8 for c in line); out[1::3] = bytes((c >> 3) & 0xfc for c in line)
            out[2::3] = bytes((c << 3) & 0xf8 for c in line); img[a:a + w * 3] = out
raw = b"".join(b"\0" + img[y * W * 3:(y + 1) * W * 3] for y in range(H))
c = lambda t, b: struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b))
open(sys.argv[1], "wb").write(b"\x89PNG\r\n\x1a\n" + c(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0)) + c(b"IDAT", zlib.compress(raw)) + c(b"IEND", b""))
