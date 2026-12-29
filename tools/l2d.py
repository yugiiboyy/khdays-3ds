"""Texturen einer L2D-Datei aus der eigenen PC-Fassung (Format: khdays-port tools/hd/theater_title.py, MIT)."""
import struct, zlib


def tim2(b, at):
    """Erstes Bild des TIM2 als (Breite, Hoehe, RGBA-Bytes); die Deckung der PS2 (0x80 = voll) auf 255 gebracht"""
    p = at + 16
    _, _, isize, hsize, colours, _, _, ctype, itype, w, h = struct.unpack_from("<IIIHHBBBBHH", b, p)
    image = p + hsize
    full = bytes(min(255, 2 * i) for i in range(256))
    if itype == 3:
        px = bytearray(b[image:image + w * h * 4])
        px[3::4] = px[3::4].translate(full)
        return w, h, px
    if itype == 2:
        rgb = b[image:image + w * h * 3]
        px = bytearray(b"\xff" * (w * h * 4))
        for k in range(3):
            px[k::4] = rgb[k::3]
        return w, h, px
    if itype == 5 and colours == 256 and ctype & 0x3F == 3:
        clut = b[image + isize:image + isize + 1024]
        order = [i if ctype & 0x80 else (i & 0xE7) | (i & 0x10) >> 1 | (i & 8) << 1 for i in range(256)]
        idx = b[image:image + w * h]
        px = bytearray(w * h * 4)
        for k in range(4):
            table = bytes(clut[4 * o + k] for o in order)
            px[k::4] = idx.translate(table.translate(full) if k == 3 else table)
        return w, h, px
    raise ValueError(f"TIM2 Art {itype}/{ctype:#x}/{colours}")


def textures(b):
    n, o = struct.unpack_from("<2i", b, 0x20)
    for i in range(n):
        base = o + struct.unpack_from("<I", b, o + 4 * i)[0]
        yield tim2(b, base + struct.unpack_from("<I", b, base + 0x18)[0])


def png(path, w, h, px):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    rows = b"".join(b"\0" + bytes(px[y * w * 4:(y + 1) * w * 4]) for y in range(h))
    open(path, "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">2I5B", w, h, 8, 6, 0, 0, 0)) +
                           chunk(b"IDAT", zlib.compress(rows, 6)) + chunk(b"IEND", b""))
