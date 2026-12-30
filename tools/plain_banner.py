"""Schlichtes Banner fuer die CIA, ohne Inhalte aus den Spielen: python tools/plain_banner.py <bild.png 512x256> <ziel.bnr>
Ein stehendes Rechteck mit dem Bild und eine kurze Stille. Der Aufbau der CGFX-Datei stammt aus bannertool (MIT, siehe THIRD_PARTY_NOTICES.md)."""
import base64, os, struct, sys, zlib
from pathlib import Path

os.environ.setdefault("FF", "")
import banner

TEMPLATE = """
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
"""


def png(path):
    """RGBA, 8 Bit, ohne Zeilensprung"""
    d, at, body = Path(path).read_bytes(), 8, b""
    w, h, depth, kind, _, _, lace = struct.unpack(">2I5B", d[16:29])
    assert d[:4] == b"\x89PNG" and (depth, kind, lace) == (8, 6, 0), "nur RGBA mit 8 Bit"
    while at < len(d):
        n, name = struct.unpack(">I4s", d[at:at + 8])
        if name == b"IDAT":
            body += d[at + 8:at + 8 + n]
        at += n + 12
    raw, row, out = zlib.decompress(body), bytes(w * 4), []
    for y in range(h):
        f, line = raw[y * (w * 4 + 1)], bytearray(raw[y * (w * 4 + 1) + 1:(y + 1) * (w * 4 + 1)])
        for i in range(w * 4):
            a, b, c = line[i - 4] if i > 3 else 0, row[i], row[i - 4] if i > 3 else 0
            if f == 4:
                p = a + b - c
                near = min((abs(p - a), 0, a), (abs(p - b), 1, b), (abs(p - c), 2, c))[2]
            line[i] = (line[i] + (0, a, b, (a + b) // 2, near if f == 4 else 0)[f]) & 255
        row = bytes(line)
        out += [tuple(row[i:i + 4]) for i in range(0, w * 4, 4)]
    return w, h, out


def main(picture, target):
    w, h, tex = png(picture)
    assert (w, h) == (banner.TW, banner.TH), f"Bild muss {banner.TW} x {banner.TH} gross sein"
    template = Path(target).with_suffix(".cgfx")
    template.write_bytes(zlib.decompress(base64.b64decode(TEMPLATE)))
    X, Y = 13.0, 6.5
    corners = [(-X, -Y, 0.0, 0.0, 0.0), (X, -Y, 0.0, 1.0, 0.0), (-X, Y, 0.0, 0.0, 1.0), (X, Y, 0.0, 1.0, 1.0)]
    g = banner.cgfx(template, tex, corners, [0, 1, 2, 1, 3, 2])
    template.unlink()
    z = banner.lz11(g)
    assert banner.unlz11(z) == g
    z += bytes(-(0x88 + len(z)) % 32)
    sound = banner.cwav(bytes(4 * 8192), 32728)
    Path(target).write_bytes(b"CBMD" + struct.pack("<2I", 0, 0x88) + bytes(0x84 - 12) + struct.pack("<I", 0x88 + len(z)) + z + sound)
    print("Banner", os.path.getsize(target), "Bytes")


if __name__ == "__main__":
    main(*sys.argv[1:3])
