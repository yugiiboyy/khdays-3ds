"""Pakete der eigenen PC-Fassung lesen (Image/*.hed und .pkg): Eintraege stehen unter der MD5-Summe ihres Namens."""
import hashlib, struct, zlib
from pathlib import Path


class Package:
    def __init__(self, hed):
        hed = Path(hed)
        h = hed.read_bytes()
        self.index = {h[i:i + 16]: struct.unpack_from("<QII", h, i + 16) for i in range(0, len(h) - 31, 32)}
        self.pkg = hed.with_suffix(".pkg").open("rb")

    def get(self, name):
        """Inhalt oder None. Der Eintrag beginnt mit Laenge, Zahl der HD-Beilagen, gepackter Laenge (-1, -2: ungepackt)."""
        e = self.index.get(hashlib.md5(name.encode()).digest())
        if e is None:
            return None
        self.pkg.seek(e[0])
        raw = self.pkg.read(e[1])
        size, extra, packed, _ = struct.unpack_from("<IIiI", raw)
        if packed >= 0:
            return zlib.decompress(raw[16:16 + packed])
        if packed != -2:
            raise ValueError(f"{name}: verschluesselt, wird nicht gelesen")
        return raw[16:16 + size]
