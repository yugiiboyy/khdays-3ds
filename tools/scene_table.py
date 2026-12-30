"""Erkennungstabelle der Zwischenszenen (Pruefsummen ihrer Skripte) und die Videos unter ihrem Szenennamen.
python tools/scene_table.py <nds> build/scenes.inc [<ffmpeg> <.../Mare/MOVIE/Days/dt> <Ziel .../khdays/video>]
Die Videos im Mare-Ordner bleiben unveraendert; fertige im Ziel werden uebersprungen, ein Abbruch schadet also nicht."""
import concurrent.futures as cf, os, shutil, struct, subprocess, sys, tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import scene_videos, skel  # noqa: E402


def write_table(nds, table):
    """Schreibt die Tabelle; Ergebnis: [(Name im Zielordner, Video der PC-Fassung)] und die Filme des Spiels"""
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
    return videos, movies


def convert(ff, source, to, jobs):
    """Ein Video der PC-Fassung und alles, was daraus wird: [(Name, "von:bis" oder "")]"""
    if all((to / (n + ".khv")).exists() for n, _ in jobs):
        return
    with tempfile.TemporaryDirectory(dir=to.parent, prefix="video_tmp_") as tmp:
        tmp = Path(tmp)
        film, whole = tmp / "film.mp4", None
        scene_videos.plain(source, film)
        for name, part in sorted(jobs, key=lambda j: j[1]):
            target, piece = to / (name + ".khv"), film
            if target.exists():
                whole = whole or (target if not part else None)
                continue
            if not part and whole:
                try:
                    os.link(whole, target)
                except OSError:
                    shutil.copyfile(whole, target)
                continue
            if part:
                a, b = part.split(":")
                piece = tmp / "teil.mp4"
                subprocess.run([ff, "-y", "-v", "error", *(["-ss", a] if a else []), *(["-to", b] if b else []), "-i", film,
                                "-c:v", "libx264", "-preset", "veryfast", "-crf", "16", "-c:a", "aac", "-b:a", "192k", piece], check=True)
            made = tmp / "fertig.khv"
            subprocess.run([sys.executable, Path(__file__).with_name("video_pack.py"), ff, piece, "-", made], check=True, stdout=subprocess.DEVNULL)
            os.replace(made, target)
            whole = whole or (target if not part else None)


def main():
    videos, movies = write_table(Path(sys.argv[1]).read_bytes(), Path(sys.argv[2]))
    if len(sys.argv) <= 3:
        return
    ff, source, to = sys.argv[3], Path(sys.argv[4]), Path(sys.argv[5])
    to.mkdir(parents=True, exist_ok=True)
    videos += [(f.stem[2:], movies.get(f.stem[2:], f.stem)) for f in sorted(source.glob("hd8*.mp4"))]
    have = {n for n, _ in videos}  # Vorspann und Abspann haben dort eigene Namen
    videos += [(n, s) for n, s in (("802", "DOP"), ("843", "DED")) if n not in have and (source / (s + ".mp4")).exists()]
    jobs, done = {}, 0
    for name, stem in videos:
        stem, _, part = stem.partition("[")
        jobs.setdefault(stem, []).append((name, part.rstrip("]")))
    with cf.ThreadPoolExecutor(max(1, min(4, (os.cpu_count() or 2) // 3))) as pool:
        work = [pool.submit(convert, ff, source / (stem + ".mp4"), to, j) for stem, j in jobs.items()]
        for w in cf.as_completed(work):
            w.result()
            done += 1
            print("Video", done, "von", len(work), flush=True)
    print(len(list(to.glob("*.khv"))), "Videos,", sum(f.stat().st_size for f in to.glob("*.khv")) >> 20, "MB")


if __name__ == "__main__":
    main()
