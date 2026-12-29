"""Prueft am eigenen ROM, ob jede Startfunktion der Overlays eine uebersetzte Fassung in ds_functions.c hat."""
import collections, glob, re, struct, sys
sys.path.insert(0, "../khdays-port/port/tools")
rom = open(glob.glob("../Kingdom Hearts*/*/*.nds")[0], "rb").read()
funcs = collections.defaultdict(set)
for a, m in re.findall(r"\{(0x[0-9a-f]+)u?,\s*(-?\d+),", open("build/gen/stage1/ds_functions.c").read()):
    funcs[int(a, 16)].add(int(m))
def blz(d):  # Rueckwaerts-LZ des DS
    if len(d) < 8: return d
    end, inc = struct.unpack("<II", d[-8:])
    if inc == 0: return d
    hdr, comp = end >> 24, end & 0xFFFFFF
    out = bytearray(d + bytes(inc)); src, dst, stop = len(d) - hdr, len(out), len(d) - comp
    while src > stop:
        src -= 1; f = out[src]
        for _ in range(8):
            if src <= stop: break
            if f & 0x80:
                src -= 2; v = out[src] | out[src + 1] << 8
                for _ in range((v >> 12) + 3):
                    dst -= 1; out[dst] = out[dst + (v & 0xFFF) + 3]
            else:
                src -= 1; dst -= 1; out[dst] = out[src]
            f <<= 1
    return bytes(out)
tab, size = struct.unpack_from("<II", rom, 0x50); fat = struct.unpack_from("<I", rom, 0x48)[0]
n = miss = 0
for o in range(tab, tab + size, 32):
    i, ram, ramsize, bss, s0, s1, fid, flags = struct.unpack_from("<8I", rom, o)
    a, b = struct.unpack_from("<II", rom, fat + fid * 8); d = rom[a:b]
    if flags >> 24 & 1: d = blz(d)
    if len(d) != ramsize: print("Overlay", i, "Groesse", len(d), "statt", ramsize)
    for p in range(s0, s1, 4):
        v = struct.unpack_from("<I", d, p - ram)[0]
        if v:
            n += 1
            if not ({i, -1, -2} & funcs[v & ~1]): miss += 1; print("Overlay", i, hex(v), "fehlt", funcs[v & ~1])
print(n, "Startfunktionen in", size // 32, "Overlays,", miss, "ohne Uebersetzung")
off, entry, ram, sz = struct.unpack_from("<4I", rom, 0x20)
main = rom[off:off + sz]; par = struct.unpack_from("<6I", main, 0x02000B68 - ram)
print("Hauptmodul", hex(ram), hex(sz), "MODULE_PARAMS", [hex(x) for x in par])
print("BLZ-Ende im Modul:", par[5] - ram, "von", len(main)); plain = blz(main[:par[5] - ram]) if par[5] else main
at, bad, k = 0x02042288 - ram, 0, 0
while True:
    v = struct.unpack_from("<I", plain, at + 4 * k)[0]
    if v == 0: break
    k += 1
    if not ({-1, -2} & funcs[v & ~1]): bad += 1; print("ctor", hex(v), "fehlt")
print(k, "Startfunktionen im Hauptmodul,", bad, "ohne Uebersetzung; entpackt", hex(len(plain)))
if "-v" in sys.argv:
    print("bekannte Funktionen:", len(funcs)); c = collections.Counter()
    for o in range(tab, tab + size, 32):
        i, ram, ramsize, bss, s0, s1, fid, flags = struct.unpack_from("<8I", rom, o); c[s1 - s0] += 1
        if i in (0, 24, 105, 107): print(i, [hex(x) for x in (ram, ramsize, bss, s0, s1, fid, flags)])
    print("Listenlaengen:", c.most_common(8))
    print("um die ctor-Liste:", [hex(x) for x in struct.unpack_from("<12I", plain, at - 16)])
    print("Texte im entpackten Modul:", re.findall(rb"[\w/ .%]{12,40}", plain)[-6:])
    # Gegenprobe: Zeiger im entpackten Modul, die genau auf bekannte Funktionen zeigen
    w = struct.unpack_from("<%dI" % (len(plain) // 4), plain); print("Zeiger auf bekannte Funktionen:", sum(v in funcs for v in w))
