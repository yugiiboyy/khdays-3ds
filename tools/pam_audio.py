"""Ton eines lesbaren PS3-Films (.PAM, ATRAC3+) als .oma, das ffmpeg lesen kann: python tools/pam_audio.py <pam> <oma>"""
import sys

d, out, p = memoryview(open(sys.argv[1], "rb").read()), bytearray(), 0x800
while p + 14 < len(d):
    if d[p:p + 3] != b"\0\0\1":
        q = bytes(d[p:p + 4096]).find(b"\0\0\1", 1)
        p += q if q > 0 else 4094
        continue
    s = d[p + 3]
    if s == 0xBA:
        p += 14 + (d[p + 13] & 7)
        continue
    n = int.from_bytes(d[p + 4:p + 6], "big")
    if s == 0xBD:
        h = 9 + d[p + 8]
        if d[p + h] == 0:  # erste Tonspur; vier Byte Kopf
            out += d[p + h + 4:p + 6 + n]
    p += 6 + n
at = out.find(b"\x0f\xd0")
params = int.from_bytes(out[at + 2:at + 4], "big")
size, frames = (params & 0x3FF) * 8 + 8, bytearray()
while out[at:at + 2] == b"\x0f\xd0" and at + 8 + size <= len(out):
    frames += out[at + 8:at + 8 + size]
    at += 8 + size
head = bytearray(96)
head[:8] = b"EA3\1\0\x60\xff\xff"
head[32], head[33:36] = 1, params.to_bytes(3, "big")
open(sys.argv[2], "wb").write(head + frames)
print(len(frames) // size, "Rahmen,", round(len(frames) // size * 2048 / 48000, 2), "s, Rest", len(out) - at)
