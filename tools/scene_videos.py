"""Lesbare Kopien der HD-Szenen aus dem eigenen Mare-Ordner (Verfahren und Szenenliste: khdays-port, MIT).
python tools/scene_videos.py <.../Mare/MOVIE/Days/dt> <Zielordner>   Die Originale bleiben unveraendert."""
import re, sys
from pathlib import Path

PORT = Path(__file__).resolve().parents[2] / "khdays-port"
text = (PORT / "tools/hd/theater_movies.py").read_text(encoding="utf-8")
SCRAMBLED = int(re.search(r"^SCRAMBLED\s*=\s*(\w+)", text, re.M)[1], 0)
PATTERN = eval(re.search(r"^PATTERN\s*=\s*(bytes\.fromhex\([^)]*\)|b\".*\"|bytes\([^)]*\))", text, re.M)[1])


def entries():
    """[(Skript, [Video, ...])] aus der Szenenliste"""
    out = []
    for raw in (PORT / "port/movies/hd_scenes.txt").read_text(encoding="utf-8").splitlines():
        w = re.sub(r"(^|\s)#.*$", "", raw).partition(";")[0].split()
        if len(w) >= 2:
            out.append((w[0], w[1:]))
    return out


def plain(src, dst):
    data = bytearray(src.read_bytes())
    if data[4:8] != b"ftyp":
        for i in range(min(SCRAMBLED, len(data))):
            data[i] ^= PATTERN[i % 16]
    assert data[4:8] == b"ftyp", f"{src}: kein bekanntes Video"
    dst.write_bytes(data)


if __name__ == "__main__":
    src, dst = Path(sys.argv[1]), Path(sys.argv[2])
    dst.mkdir(parents=True, exist_ok=True)
    files = sorted(src.glob("*.mp4"))
    for f in files:
        if not (dst / f.name).exists():
            plain(f, dst / f.name)
    print(len(files), "Videos lesbar in", dst)
