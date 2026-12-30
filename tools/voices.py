"""Stimmen der Tagebuch-Seiten aus dem eigenen Mare-Ordner: python tools/voices.py <ffmpeg> <.../Days/dt> <Ziel .../video>"""
import subprocess, sys, tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import scene_videos  # noqa: E402
ff, src, to = sys.argv[1], Path(sys.argv[2]), Path(sys.argv[3])
for key, words in scene_videos.entries():
    if key.startswith("mnl#"):
        with tempfile.TemporaryDirectory() as tmp:
            film, out = Path(tmp, "a.mp4"), to / f"mnl_{key[4:]}.pcm"
            scene_videos.plain(src / (words[0] + ".mp4"), film)
            if out.exists():
                continue
            subprocess.run([ff, "-y", "-v", "error", "-i", film, "-vn", "-ac", "1", "-ar", "32000", "-f", "s16le", out], check=True)
            print(out.name, round(out.stat().st_size / 64000, 1), "s")
