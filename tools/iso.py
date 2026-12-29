"""Liest ISO-9660-Abbilder nur lesend: python tools/iso.py <iso> [Filter] | --get <Pfad in der ISO> <Ziel>"""
import struct, sys


class Iso:
    def __init__(self, path):
        self.f = open(path, "rb")
        self.files = {}
        self.f.seek(16 * 2048)
        pvd = self.f.read(2048)
        assert pvd[1:6] == b"CD001", "kein ISO 9660"
        self.name = pvd[40:72].decode("ascii", "replace").strip()
        self._walk(*struct.unpack_from("<I4xI", pvd, 156 + 2), "")

    def _walk(self, lba, size, base):
        self.f.seek(lba * 2048)
        data, at = self.f.read(size), 0
        while at < len(data):
            n = data[at]
            if n == 0:
                at = (at // 2048 + 1) * 2048
                continue
            where, length = struct.unpack_from("<I4xI", data, at + 2)
            flags, ln = data[at + 25], data[at + 32]
            name = data[at + 33 : at + 33 + ln]
            if name not in (b"\0", b"\1"):
                path = base + "/" + name.decode("latin-1").split(";")[0]
                if flags & 2:
                    self._walk(where, length, path)
                else:  # grosse Dateien stehen in mehreren Stuecken im Verzeichnis
                    self.files.setdefault(path, []).append((where, length))
            at += n

    def size(self, path):
        return sum(n for _, n in self.files[path])

    def read(self, path, at=0, count=None):
        out, left = [], self.size(path) - at if count is None else count
        for where, length in self.files[path]:
            if at >= length:
                at -= length
                continue
            n = min(left, length - at)
            self.f.seek(where * 2048 + at)
            out.append(self.f.read(n))
            left, at = left - n, 0
            if left <= 0:
                break
        return b"".join(out)


if __name__ == "__main__":
    iso = Iso(sys.argv[1])
    if len(sys.argv) > 4 and sys.argv[2] == "--get":
        with open(sys.argv[4], "wb") as out:
            total = iso.size(sys.argv[3])
            for at in range(0, total, 1 << 24):
                out.write(iso.read(sys.argv[3], at, min(1 << 24, total - at)))
    else:
        want = sys.argv[2].lower() if len(sys.argv) > 2 else ""
        print(iso.name, len(iso.files), "Dateien")
        for p in sorted(iso.files):
            if want in p.lower():
                print(f"{iso.size(p):>12} {p}")
