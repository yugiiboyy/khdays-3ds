"""Sucht einen Namen in den deutschen KH2-Texten und zeigt den englischen daneben: python tools/kh2_names.py <Wort> [Nachbarn]"""
import struct, sys
def dec(x):
    o = ''
    for c in x:
        if 0x2E <= c <= 0x47: o += chr(c - 0x2E + 65)
        elif 0x9A <= c <= 0xB3: o += chr(c - 0x9A + 97)
        elif 0x90 <= c <= 0x99: o += chr(c - 0x90 + 48)
        elif c in (1, 2): o += ' '
        else: o += {0xba: 'ä', 0xc7: 'ö', 0xcb: 'ü', 0xb6: 'ß'}.get(c, f'<{c:02x}>')
    return o
def table(l):
    b = open(f'build/kh2text/original/msg/{l}/sys.bar', 'rb').read()
    off, size = struct.unpack_from('<ii', b, 24); d = b[off:off + size]
    return {m: dec(d[o:d.find(b'\0', o)]) for m, o in (struct.unpack_from('<ii', d, 8 + 8 * k) for k in range(struct.unpack_from('<i', d, 4)[0]))}
g, u = table('gr'), table('us')
n = int(sys.argv[2]) if len(sys.argv) > 2 else 0
for i in sorted(g):
    if sys.argv[1].lower() in g[i].lower():
        for k in range(i - n, i + n + 2): print(hex(k), '|', g.get(k, '')[:110], '|', u.get(k, '')[:110])
