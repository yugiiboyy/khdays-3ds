"""Uebersetzt den vorbereiteten Spielcode (build/gen, tools/prepare3ds.py): python tools/compile_game.py [ordner] [weitere Schalter fuer gcc]
Dasselbe wie make -f game.mk, aber rund dreimal so schnell: die gut 24000 Dateien sind winzig, fast die ganze Zeit geht fuer das
Starten von Programmen drauf. Deshalb bekommt jeder gcc viele Dateien auf einmal, ohne make und ohne Zwischendateien.
Uebersetzt wird nur, was fehlt oder aelter als seine Quelle ist. Einzelne Dateien der Dekompilierung uebersetzen nicht, das Spiel
braucht sie nicht; link.sh meldet, was fehlt."""
import os, re, subprocess, sys
from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CC = "C:/devkitPro/devkitARM/bin/arm-none-eabi-gcc.exe"
AT_ONCE = 24


def flags():
    """die Schalter aus game.mk, Pfade absolut, weil gcc im Zielordner laeuft"""
    text = (ROOT / "game.mk").read_text(encoding="utf-8").replace("\\\n", " ")
    arch, rest = (re.search(rf"^{n}\s*:=(.*)$", text, re.M)[1].replace("$(ARCH)", "").split() for n in ("ARCH", "CFLAGS"))
    root = ROOT.as_posix()
    return arch + [re.sub(r"^(-I)?(build|compat)/", lambda m: f"{m[1] or ''}{root}/{m[2]}/", f) for f in rest]


def main():
    out = ROOT / (sys.argv[1] if len(sys.argv) > 1 else "build/game")
    gen = ROOT / "build/gen/src"
    common = flags() + sys.argv[2:]
    listed = re.findall(r"^(\S+\.c)\b", (ROOT / "build/gen/sources.mk").read_text(encoding="utf-8"), re.M)
    todo = defaultdict(list)
    for name in listed:
        source, made = gen / name, out / (name + ".o")
        try:
            if made.stat().st_mtime_ns > source.stat().st_mtime_ns:
                continue
        except FileNotFoundError:
            pass
        todo[made.parent].append(source)
    tmp = ROOT / "build/tmp"
    tmp.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, TMP=str(tmp), TEMP=str(tmp), TMPDIR=str(tmp))
    groups = []
    for folder, sources in todo.items():
        folder.mkdir(parents=True, exist_ok=True)
        groups += [(folder, sources[i:i + AT_ONCE]) for i in range(0, len(sources), AT_ONCE)]
    total, done, failed = sum(len(g) for _, g in groups), len(listed) - sum(len(g) for _, g in groups), []

    def compile(group):
        folder, sources = group
        # gcc legt name.o an; erst danach bekommt es seinen Namen name.c.o: Halbfertiges zaehlt so nie als fertig
        r = subprocess.run([CC, *common, "-pipe", *(s.as_posix() for s in sources)], cwd=folder, env=env, stdin=subprocess.DEVNULL,
                           capture_output=True, text=True, encoding="utf-8", errors="replace", creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        bad = []
        for s in sources:
            made = folder / (s.stem + ".o")
            if made.exists():
                made.replace(folder / (s.name + ".o"))
            else:
                bad.append(s)
        return len(sources), bad, r.stderr

    with ThreadPoolExecutor(os.cpu_count() or 4) as pool:
        for job in as_completed([pool.submit(compile, g) for g in groups]):
            n, bad, text = job.result()
            done += n
            failed += bad
            if bad:
                print(text[-600:])
            print(f"Spielcode {done} von {len(listed)}", flush=True)
    print(f"{total} uebersetzt, {len(failed)} gingen nicht:", *(f.name for f in failed[:10]))
    return 1 if failed and len(failed) > len(listed) // 20 else 0


if __name__ == "__main__":
    sys.exit(main())
