"""Klaenge der Systembank aus der eigenen KH2-ISO nach PCM (32000 Hz, mono, s16).
python tools/kh2_tones.py <iso> <Ordner> <Nummer>[:Name]...  |  ohne Nummern: Liste mit Laenge und Tonhoehe"""
import array, struct, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from kh2img import Kh2, unpack
RATE = 32000
F = ((0, 0), (60, 0), (115, -52), (98, -55), (122, -60))
class Bank:
    def __init__(self, iso):
        k = Kh2(iso); base = k.iso.files["/KH2.IMG"][0][0] * 2048; self.s = self.w = None
        for b, o, n in sorted(k.index.values(), key=lambda v: -v[1]): # die Systembank ist SeBlock 0, ihre Wellen WD 0
            if self.s and self.w: break
            head = k.iso.read("/KH2.IMG", o * 2048, 16)
            if head[:10] == b"SeBlock\0\0\0" and not self.s or head[:4] == b"WD\0\0" and not self.w:
                d = k.iso.read("/KH2.IMG", o * 2048, ((b & 0x3FFF) + 1) * 2048 if b & 0x4000 else n)
                d = unpack(d) if b & 0x4000 else d
                if head[0] == 0x53: self.s = d
                else: self.w = d
        n = struct.unpack_from("<H", self.s, 10)[0]; self.off = struct.unpack_from(f"<{n}I", self.s, 0x14); self.at = 0x14 + 4 * n
        ni, nr = struct.unpack_from("<II", self.w, 8); self.regions = [r for r in struct.unpack_from(f"<{ni}I", self.w, 0x20)]
        self.data = 0x20 + (ni + 3) // 4 * 16 + nr * 32
    def wave(self, i):
        """Werte, Beginn der Schleife, Rate bei Taste 60 (die Stimmung zaehlt ab 48000 Hz)"""
        r = self.regions[i]; start, loop = struct.unpack_from("<II", self.w, r + 4); tune = struct.unpack_from("<i", self.w, r + 16)[0] / (1 << 24)
        p, out, h1, h2, back = self.data + start, [], 0, 0, False
        while p + 16 <= len(self.w):
            head, flag = self.w[p], self.w[p + 1]; k1, k2 = F[min(head >> 4, 4)]; sh = head & 15
            for x in self.w[p + 2 : p + 16]:
                for n in (x & 15, x >> 4):
                    v = ((n - 16 if n > 7 else n) << 12 >> sh) + (h1 * k1 + h2 * k2 >> 6); v = max(-32768, min(32767, v)); out.append(v); h2, h1 = h1, v
            p += 16
            if flag & 1: back = bool(flag & 2); break
        return out, 48000 * 2 ** ((tune + 60 - self.w[r + 20]) / 12), back
    def tracks(self, i):
        a = self.off[i]; ends = [o for o in self.off if o != 0xFFFFFFFF and o > a] + [len(self.s) - self.at]; d = self.s[self.at + a : self.at + min(ends)]
        for n in range(1, 17):
            ls = struct.unpack_from(f"<{n}H", d, 1)
            if 1 + 2 * n + sum(ls) + 4 == len(d): break
        else: raise ValueError((i, "Spuren"))
        p = 1 + 2 * n
        for l in ls: yield d[p : p + l]; p += l
    def render(self, i, tick=1 / 60):
        """nur Noten, Lautstaerke und Instrument; was sonst noch in der Spur steht, bestimmt den Klang kaum"""
        size = {0x20: 1, 0x21: 2, 0x22: 1, 0x23: 1, 0x24: 1, 0x26: 1, 0x12: 1, 0x11: 2, 0x13: 2, 0x18: 0, 0x10: 0, 0x2A: 0, 0x60: 0, 0x61: 0, 0x31: 1, 0x34: 1, 0x37: 1, 0x39: 2, 0x2C: 2, 0x5A: 1, 0x5B: 2, 0x04: 0, 0x05: 0, 0x02: 0, 0x03: 0, 0x40: 3, 0x78: 2, 0x28: 1, 0x35: 1, 0x38: 1, 0x30: 0, 0x07: 0, 0x3C: 1, 0x70: 1, 0x50: 2}
        mix, notes, odd = [], [], set()
        for d in self.tracks(i):
            p, now, ins, vol, on, last = 0, 0.0, 0, 127, None, 60
            while p < len(d):
                dt = d[p]; p += 1
                if dt & 128: dt = (dt & 127) << 7 | d[p]; p += 1
                now += dt * tick
                if p >= len(d): break
                op = d[p]; p += 1
                if op in (0x10, 0x11, 0x12, 0x13, 0x18, 0) and on is not None: on[4] = now; on = None
                if op == 0: break
                if op not in size: odd.add(hex(op)); break
                a = d[p : p + size[op]]; p += size[op]
                if op == 0x20: ins = a[0]
                elif op == 0x21: ins = a[1]
                elif op == 0x22: vol = a[0]
                elif op in (0x10, 0x11, 0x12, 0x13):
                    if op in (0x11, 0x12): last = a[0]
                    on = [now, ins, vol, last, None]; notes.append(on)
        for at, ins, vol, key, end in notes:
            if ins >= len(self.regions): odd.add(f"Instrument {ins}"); continue
            w, rate, back = self.wave(ins); w += [0, 0]; step = rate * 2 ** ((key - 60) / 12) / RATE; n = max(0, int((len(w) - 2) / step)); o = int(at * RATE)
            mix += [0.0] * (o + n - len(mix)); stop = int((end - at) * RATE) if end is not None else n
            for k in range(n):
                x = k * step; j = int(x); v = w[j] + (w[j + 1] - w[j]) * (x - j); g = 1.0 if k < stop else max(0.0, 1 - (k - stop) / 4800)
                mix[o + k] += v * vol / 127 * g
        return mix, notes, odd
def save(path, mix, top=22000):
    while mix and abs(mix[-1]) < 40: mix.pop()
    g = min(top / max(1, max(map(abs, mix))), 3); fade = min(320, len(mix))
    for k in range(fade): mix[-1 - k] *= k / fade
    Path(path).write_bytes(array.array("h", (int(v * g) for v in mix)).tobytes())
if __name__ == "__main__":
    b = Bank(sys.argv[1])
    if len(sys.argv) > 3:
        Path(sys.argv[2]).mkdir(parents=True, exist_ok=True)
        for a in sys.argv[3:]:
            i, _, name = a.partition(":"); m, notes, odd = b.render(int(i)); save(f"{sys.argv[2]}/{name or 'se' + i}.pcm", m); print(i, name, f"{len(m) / RATE:.2f} s", [(round(n[0], 2), n[1], n[2], n[3]) for n in notes][:8], odd or "")
