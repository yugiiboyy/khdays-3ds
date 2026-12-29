"""Erkennungstabelle der Zwischenszenen (Pruefsummen ihrer Skripte) und die Videos unter ihrem Szenennamen.
python tools/scene_table.py <nds> build/scenes.inc [<ffmpeg> <mp4-Ordner> <khv-Ordner> <Ziel .../khdays/video>]"""
import os, struct, subprocess, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import scene_videos, skel  # noqa: E402

nds, table = Path(sys.argv[1]).read_bytes(), Path(sys.argv[2])
scripts = {}
for name, b in skel.nds_files(nds):
    if name.startswith("ev/EV_") and name.endswith(".p2"):
        for sub, e in skel.entries(name, b):
            scripts["EV_" + name[6:-3] + sub] = e
rows, videos, movies = [], [], {}
for key, words in scene_videos.entries():
    skip = words[0] == "skip"
    if key.startswith("mv#"):
        movies[key[3:]] = words[0]
    if not key.startswith("EV_") or words[0] == "off":
        continue
    e = scripts.get(key)
    if e is None or len(e) < 8:
        print("nicht im ROM:", key)
        continue
    h = 0x811C9DC5
    for w in struct.unpack_from(f"<{len(e) // 4}I", e):
        h = (h ^ w) * 0x01000193 & 0xFFFFFFFF
    file = words[1][2:] if skip else key.replace("#", "_")
    rows.append((struct.unpack_from("<I", e)[0], len(e) // 4, h, int(skip), file))
    if not skip:
        assert len(words) == 1, key
        videos.append((file, words[0]))
assert len({r[:3] for r in rows}) == len(rows), "zwei Szenen mit demselben Skript"
table.write_text("".join('{0x%08xu, %d, 0x%08xu, %d, "%s"},\n' % r for r in rows), encoding="utf-8", newline="\n")
print(len(rows), "Szenen in", table)
if len(sys.argv) > 3:
    ff, mp4, khv, to = sys.argv[3], *map(Path, sys.argv[4:7])
    to.mkdir(parents=True, exist_ok=True)
    for f in sorted(mp4.glob("hd8*.mp4")):
        videos.append((f.stem[2:], movies.get(f.stem[2:], f.stem)))
    for file, stem in videos:
        target, (stem, _, part) = to / (file + ".khv"), stem.partition("[")
        if target.exists():
            continue
        if not part and (khv / (stem + ".khv")).exists():
            os.link(khv / (stem + ".khv"), target)
            continue
        film = mp4 / (stem + ".mp4")
        if part:
            a, b = part.rstrip("]").split(":")
            film = khv / (file + ".mp4")
            subprocess.run([ff, "-y", "-v", "error", *(["-ss", a] if a else []), *(["-to", b] if b else []), "-i", mp4 / (stem + ".mp4"),
                            "-c:v", "libx264", "-preset", "veryfast", "-crf", "16", "-c:a", "aac", "-b:a", "192k", film], check=True)
        subprocess.run([sys.executable, Path(__file__).with_name("video_pack.py"), ff, film, "-", target], check=True)
    print(len(list(to.glob("*.khv"))), "Videos in", to, sum(f.stat().st_size for f in to.glob("*.khv")) >> 20, "MB")
