"""Misst, ab wann die umgewandelten HD-Szenen am Ende schwarz und zugleich stumm sind; schreibt build/film_ends.inc fuer
source/video.c (der Film endet dann kurz nach diesem Bild).  python tools/film_ends.py <ffmpeg.exe> <Ordner der .khv>"""
import concurrent.futures as cf, glob, os, re, struct, subprocess, sys
FPS, KEEP, LEAST = 30000 / 1001, 0.4, 1.0
ff, folder = sys.argv[1], sys.argv[2]
def measure(path):
    with open(path, "rb") as f:
        frames, block = struct.unpack("<8I", f.read(32))[3::4]
        size, at, pics, loud, blocks, first = os.path.getsize(path), 32, [], 0.0, 0, max(0, frames - int(14 * FPS))
        n = 0
        while at < size:
            f.seek(at)
            raw = f.read(4)
            if len(raw) < 4: break
            k = struct.unpack("<I", raw)[0]; length = k & 0x7fffffff
            if k >> 31:
                l, li, _, r, ri, _ = struct.unpack("<hBBhBB", f.read(8))
                if max(li, ri) > 22 or max(abs(l), abs(r)) > 250: loud = (blocks + 1) * (block - 7) / 48000
                blocks += 1
            else:
                if n >= first: pics.append(f.read(length))
                n += 1
            at += 4 + length
    err = subprocess.run([ff, "-hide_banner", "-threads", "1", "-f", "mjpeg", "-framerate", "30000/1001", "-i", "-", "-vf", "blackdetect=d=0.2:pix_th=0.06:pic_th=0.995",
                          "-f", "null", "-"], input=b"".join(pics), capture_output=True).stderr.decode(errors="replace")
    black = [(float(a), float(b)) for a, b in re.findall(r"black_start:([\d.]+) black_end:([\d.]+)", err)]
    if not black or black[-1][1] < len(pics) / FPS - 0.2: return path, frames, 0
    dark = first / FPS + black[-1][0]
    return path, frames, max(dark, loud)
with cf.ThreadPoolExecutor(4) as pool: found = list(pool.map(measure, sorted(glob.glob(folder + "/*.khv"))))
rows = [(os.path.basename(p)[:-4], n, end, n / FPS - end) for p, n, end in found if end and n / FPS - end > LEAST and end > 3]
for name, n, end, tail in sorted(rows, key=lambda r: -r[3]): print(f"{name:10} {n / FPS:6.1f} s, davon am Ende {tail:4.1f} s schwarz und stumm")
print(len(found), "Filme,", len(rows), "werden gekuerzt")
open("build/film_ends.inc", "w", newline="\n").write("".join(f'{{"{name}", {n}, {int((end + KEEP) * FPS)}}},\n' for name, n, end, _ in rows))
