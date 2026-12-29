"""3dsxtool verschiebt auch Verweise auf absolute Symbole (unsere festen DS-Adressen). Die Werte stehen nach dem Linken
schon im Programm, deshalb werden diese Verschiebungseintraege hier zu R_ARM_NONE.

Aufruf: python tools/fix_relocs.py programm.elf
"""
import struct
import sys

SHT_REL, SHN_ABS, R_ARM_NONE = 9, 0xFFF1, 0


def main(path):
    data = bytearray(open(path, "rb").read())
    shoff = struct.unpack_from("<I", data, 0x20)[0]
    size, count = struct.unpack_from("<HH", data, 0x2E)
    sections = [struct.unpack_from("<10I", data, shoff + i * size) for i in range(count)]
    fixed = 0
    for s in sections:
        if s[1] != SHT_REL:
            continue
        symbols = sections[s[6]][4]
        for at in range(s[4], s[4] + s[5], 8):
            info = struct.unpack_from("<I", data, at + 4)[0]
            if struct.unpack_from("<H", data, symbols + (info >> 8) * 16 + 14)[0] == SHN_ABS:
                struct.pack_into("<I", data, at + 4, R_ARM_NONE)
                fixed += 1
    open(path, "wb").write(data)
    print(fixed, "Verweise auf feste Adressen festgeschrieben")


main(sys.argv[1])
