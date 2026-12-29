"""Dateien aus KH2.IMG (eigene PS2-ISO von KH2 Final Mix), nur lesend.
python tools/kh2img.py <iso> --has <Name>... | --get <Name> <Ziel>"""
import struct, sys
from pathlib import Path
from iso import Iso


def hash32(name):
    c = 0xFFFFFFFF
    for b in name.encode():
        c ^= b << 24
        for _ in range(8):
            c = ((c << 1) ^ 0x4C11DB7 if c & 0x80000000 else c << 1) & 0xFFFFFFFF
    return ~c & 0xFFFFFFFF


def hash16(name):
    c = 0xFFFF
    for b in reversed(name.encode()):
        c ^= b << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021 if c & 0x8000 else c << 1) & 0xFFFF
    return ~c & 0xFFFF


def unpack(src):
    at = len(src) - 1
    while src[at] == 0:
        at -= 1
    key, size = src[at], src[at - 1] | src[at - 2] << 8 | src[at - 3] << 16 | src[at - 4] << 24
    at -= 5
    out, to = bytearray(size), size - 1
    while to >= 0 and at >= 0:
        b = src[at]
        at -= 1
        if b == key and at >= 0:
            back = src[at]
            at -= 1
            if back > 0 and at >= 0:
                n = src[at] + 3
                at -= 1
                while n and to >= 0:
                    out[to] = out[to + back] if to + back < size else 0
                    to -= 1
                    n -= 1
                continue
        out[to] = b
        to -= 1
    return bytes(out)


def check_bar(name, d):
    """Die Groesse allein verraet keinen Entpackfehler: jeder BAR-Eintrag muss in die Datei passen."""
    if d[:4] != b"BAR\1":
        return
    n = struct.unpack_from("<I", d, 4)[0]
    assert 16 + 16 * n <= len(d), (name, "BAR-Eintraege", n)
    for i in range(n):
        at, size = struct.unpack_from("<II", d, 16 + 16 * i + 8)
        assert at + size <= len(d), (name, "BAR-Eintrag", i, at, size)


class Kh2:
    def __init__(self, iso):
        self.iso = Iso(iso)
        self.index = {}
        self._add(self.iso.read("/KH2.IDX"))
        self.main = len(self.index)

    def _add(self, d):
        for i in range(struct.unpack_from("<I", d)[0]):
            h32, h16, blocks, offset, size = struct.unpack_from("<IHHII", d, 4 + 16 * i)
            self.index[h32, h16] = blocks, offset, size

    def has(self, name):
        return self.index.get((hash32(name), hash16(name)))

    def get(self, name):
        blocks, offset, size = self.has(name)
        if not blocks & 0x4000:
            return self.iso.read("/KH2.IMG", offset * 2048, size)
        data = unpack(self.iso.read("/KH2.IMG", offset * 2048, ((blocks & 0x3FFF) + 1) * 2048))
        assert len(data) == size, (name, len(data), size)
        check_bar(name, data)
        return data


if __name__ == "__main__":
    k = Kh2(sys.argv[1])
    if sys.argv[2] == "--get":
        Path(sys.argv[4]).write_bytes(k.get(sys.argv[3]))
    else:
        print(k.main, "Eintraege")
        for n in sys.argv[3:]:
            print(n, k.has(n))
