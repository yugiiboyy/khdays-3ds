"""python tools/smdh.py <datei.smdh>: Kennzeichen fuer ein 3D-Banner (0x20), sonst zeigt das HOME-Menue es flach oder gar nicht"""
import struct, sys
d = bytearray(open(sys.argv[1], "rb").read()); assert d[:4] == b"SMDH" and len(d) == 0x36C0
struct.pack_into("<I", d, 0x2028, struct.unpack_from("<I", d, 0x2028)[0] | 0x21 | 4)
open(sys.argv[1], "wb").write(d); print("SMDH-Kennzeichen", hex(struct.unpack_from("<I", d, 0x2028)[0]))
