"""Spielstaende von Days ansehen und einzelne Plaetze uebertragen, das Original bleibt unveraendert.
python tools/saves.py <datei.sav>... | --copy <von.sav> <Platz> <nach.sav> <Platz> <Ziel.sav>"""
import hashlib, struct, sys
from pathlib import Path
COPY, START, STATE = 0x2018, 0x20, 0x1CAC
def valid(c): return struct.unpack_from("<I", c)[0] == 0xC8F592A6 and hashlib.sha1(c[0x18:0x18 + STATE]).digest() == c[4:0x18]
def bit(at): return BASE + at // 32 * 4 + 3 - (at % 32 >> 3), 7 - (at & 7) # 32-Bit-Worte, hoechstes Bit zuerst
def field(state, at, bits): # wie GameState_GetField
    v = 0
    for i in range(bits): o, s = bit(at + i); v = v << 1 | state[o] >> s & 1
    return v
def put(state, at, bits, v):
    for i in range(bits):
        o, s = bit(at + i); state[o] = state[o] & ~(1 << s) | (v >> bits - 1 - i & 1) << s
BASE = 0x10
def slot(d, s, n): return d[START + (s * 2 + n) * COPY:][:COPY]
def show(p):
    d = Path(p).read_bytes(); print(p, len(d), "Bytes, Kopf", d[:0x20].hex())
    for s in range(3):
        out = []
        for n in range(2):
            c = slot(d, s, n)
            if set(c[:32]) <= {0, 0xFF}: out.append("leer"); continue
            if not valid(c): out.append("UNGUELTIG " + c[:8].hex()); continue
            st = c[0x18:0x18 + STATE]; sec, _, munny = struct.unpack_from("<iii", st)
            out.append(f"gueltig: Tag {field(st, 0, 9)}, {munny} Taler, {sec // 3600}:{sec // 60 % 60:02} h, Zaehler {field(st, 0xc77, 16) << 16 | field(st, 0xc87, 16)}")
        print(f"  Platz {s + 1}: {out[0]} | zweite Abschrift: {out[1]}")
if __name__ == "__main__":
    if sys.argv[1] == "--copy":
        src, a, dst, b, to = sys.argv[2], int(sys.argv[3]) - 1, sys.argv[4], int(sys.argv[5]) - 1, sys.argv[6]
        s, d = Path(src).read_bytes(), bytearray(Path(dst).read_bytes())
        good = next(c for c in (slot(s, a, 0), slot(s, a, 1)) if valid(c))
        c = bytearray(good); st = c[0x18:0x18 + STATE]; put(st, 0xc98, 2, b) # der Stand kennt seinen Platz
        c[0x18:0x18 + STATE] = st; c[4:0x18] = hashlib.sha1(st).digest(); assert valid(c)
        for n in range(2): d[START + (b * 2 + n) * COPY : START + (b * 2 + n + 1) * COPY] = c
        Path(to).write_bytes(d); show(to)
    else:
        for p in sys.argv[1:]: show(p)
