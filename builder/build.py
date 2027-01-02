"""Baut aus den eigenen Spieldateien den fertigen Ordner fuer die SD-Karte. Gestartet wird er vom Fenster (Builder.cmd), geht aber auch so:
python builder/build.py auftrag.json
auftrag.json: {"rom": "...nds", "work": "C:/khdays-builder", "iso": "", "pc": "", "ffmpeg": "", "language": "en", "figures": false, "menus": false, "videos": false, "cia": false,
               "combat": true, "abilities": true, "cloth": true}
Alle Spieldateien werden nur gelesen. Fertige Schritte merkt sich der Arbeitsordner: nach einem Abbruch geht es dort weiter."""
import hashlib, http.client, io, json, os, re, shutil, subprocess, sys, threading, time, urllib.request, zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
DKP = Path("C:/devkitPro")
MSYS = DKP / "msys2/usr/bin"
PORT = "2037f79a171524eafcf40a1d641b16da14667a64"
DECOMP = "93535afd7ca082f3d856bbf1cadae65be16d44ba"
GITHUB = os.environ.get("KHDAYS_GITHUB", "https://github.com/Yokimitsuro")
# wie in khdays-port/tools/supported_roms.json
ROMS = {"3cbbe3f15b49fc26f43edaf0050899b3cc1091a25e7a496373409c7c8c6fd0cb": "US", "1ecf5e7a41a2ae48e7c5fd3f678e5a79e854d843f1a1fa3a952a41b14e51ec4f": "EU"}
NEEDED = ["devkitARM/bin/arm-none-eabi-g++.exe", "libctru/include/3ds.h", "libctru/include/citro3d.h", "tools/bin/3dsxtool.exe",
          "tools/bin/smdhtool.exe", "tools/bin/picasso.exe", "tools/bin/bin2s.exe", "msys2/usr/bin/make.exe", "msys2/usr/bin/sh.exe"]
# baut die CIA; Pruefsumme wie auf der Seite des Projekts angegeben
MAKEROM = ("https://github.com/3DSGuy/Project_CTR/releases/download/makerom-v0.19.0/makerom-v0.19.0-win_x86_64.zip",
           "88df4455e60556374e202d507f54ee03fac7493ec9554ab853157524b6d69db0")
NO_WINDOW = getattr(subprocess, "CREATE_NO_WINDOW", 0)


class Stop(Exception):
    """Fehler mit einer Kennung, die das Fenster uebersetzt: rom, iso, pc, tools, download, space, path, build"""
    def __init__(self, code, text):
        super().__init__(text)
        self.code = code


class Builder:
    def __init__(self, job):
        self.job = job
        self.work = Path(job["work"])
        if re.search(r"[^A-Za-z0-9_.:/\\-]", str(self.work)):
            raise Stop("path", f"Only letters, digits, - and _ are allowed in the work folder: {self.work}")
        if re.match(r"[A-Za-z]:[\\/]?$", str(self.work)) or REPO == self.work.resolve() or self.work.resolve() in REPO.parents:
            raise Stop("path", f"The work folder must be a folder of its own: {self.work}")
        self.work.mkdir(parents=True, exist_ok=True)
        self.log_file = open(self.work / "builder.log", "w", encoding="utf-8", buffering=1)
        self.src, self.port = self.work / "khdays-3ds", self.work / "khdays-port"
        self.sd = self.work / "SD/3ds/khdays"
        self.kh2 = self.sd / "kh2"
        self.marks = self.work / "schritte"
        self.marks.mkdir(exist_ok=True)
        self.rom = Path(job["rom"])
        self.lang = "de" if job.get("language") == "de" else "en"
        self.figures, self.menus, self.videos, self.cia = (bool(job.get(k)) for k in ("figures", "menus", "videos", "cia"))
        self.iso, self.pc, self.ff = Path(job.get("iso") or "-"), Path(job.get("pc") or "-"), job.get("ffmpeg") or ""
        self.jobs = os.cpu_count() or 4
        shims = self.work / "bin"
        shims.mkdir(exist_ok=True)
        # link.sh ruft "python": genau das, das hier laeuft
        (shims / "python").write_text('#!/bin/sh\nexec "$(cygpath -u "$KHPY")" "$@"\n', encoding="ascii", newline="\n")
        self.env = dict(os.environ, KHPY=sys.executable, PYTHONIOENCODING="utf-8", PYTHONUNBUFFERED="1", EXTRA="", KHDAYS_LANG=self.lang,
                        PATH=os.pathsep.join([str(shims), str(MSYS), os.environ.get("PATH", "")]))

    def say(self, *text):
        line = " ".join(map(str, text))
        self.log_file.write(line + "\n")
        try:
            print(line, flush=True)
        except (OSError, UnicodeError, AttributeError):  # pythonw hat keine Ausgabe
            pass

    def run(self, *cmd, watch=None):
        """Ein Programm im Arbeitsstand; seine Ausgabe geht ins Protokoll. `watch(zeile)` darf den Fortschritt melden."""
        self.say("$", *cmd)
        p = subprocess.Popen([str(c) for c in cmd], cwd=self.src, env=self.env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                             stderr=subprocess.STDOUT, text=True, encoding="utf-8", errors="replace", creationflags=NO_WINDOW)
        tail = []
        for line in p.stdout:
            line = line.rstrip()
            self.log_file.write(line + "\n")
            tail = (tail + [line])[-12:]
            if watch:
                watch(line)
        if p.wait():
            raise Stop("build", f"{Path(str(cmd[0])).name} {' '.join(str(c) for c in cmd[1:3])}: " + " | ".join(tail[-4:]))

    def tool(self, name, *args, watch=None):
        self.run(sys.executable, f"tools/{name}.py", *args, watch=watch)

    def part(self, share):
        self.say(f"@teil {max(0.0, min(1.0, share)):.3f}")

    # --- Schritte ---
    def check(self):
        if not self.rom.is_file():
            raise Stop("rom", f"File not found: {self.rom}")
        digest = hashlib.sha256()
        with self.rom.open("rb") as f:
            while chunk := f.read(1 << 22):
                digest.update(chunk)
        region = ROMS.get(digest.hexdigest())
        if region is None:
            raise Stop("rom", f"Neither the unmodified USA copy (YKGE) nor the European one (YKGP), SHA-256 {digest.hexdigest()}")
        if region == "US" and self.lang != "en":  # nur Englisch und Franzoesisch auf der Karte
            self.lang = self.env["KHDAYS_LANG"] = "en"
        self.kh2_lang = {"de": "gr", "en": "us"}[self.lang]
        missing = [n for n in NEEDED if not (DKP / n).exists()]
        if missing:
            raise Stop("tools", "Missing in C:/devkitPro: " + ", ".join(missing))
        if self.figures or self.menus:
            if not self.iso.is_file():
                raise Stop("iso", f"File not found: {self.iso}")
            sys.path.insert(0, str(REPO / "tools"))
            try:
                from kh2img import Kh2
                assert Kh2(str(self.iso)).has("obj/P_EX110.mdlx") is not None
            except Exception as e:
                raise Stop("iso", f"Not a PS2 image of Kingdom Hearts II Final Mix ({type(e).__name__}): {self.iso}")
        self.font = self.exe = self.mare = self.films = None
        if self.menus or self.videos:
            try:
                subprocess.run([self.ff, "-version"], check=True, capture_output=True, creationflags=NO_WINDOW)
            except (OSError, subprocess.CalledProcessError):
                raise Stop("tools", "ffmpeg is missing or does not start")
            root = self.pc
            first = lambda *patterns: next((f for p in patterns for f in sorted(root.glob(p))), None)
            self.mare = first("Image/Mare.hed", "Image/*/Mare.hed", "Mare.hed")
            self.font = first("Image/dt/kh2_first.hed", "Image/*/kh2_first.hed", "kh2_first.hed")
            self.exe = first("KINGDOM HEARTS II FINAL MIX.exe", "*/KINGDOM HEARTS II FINAL MIX.exe")
            self.films = first("STEAM/Mare/MOVIE/Days/dt", "Mare/MOVIE/Days/dt", "*/Mare/MOVIE/Days/*", "Mare/MOVIE/Days/*")
            wanted = {"Image/Mare.hed": self.mare}
            if self.menus:
                wanted |= {"Image/dt/kh2_first.hed": self.font, "KINGDOM HEARTS II FINAL MIX.exe": self.exe}
            if self.videos:
                wanted["Mare/MOVIE/Days"] = self.films
            missing = [n for n, f in wanted.items() if f is None]
            if missing:
                raise Stop("pc", "Missing in the folder of the PC version: " + ", ".join(missing))
        need = 3 + 7 * self.videos
        if shutil.disk_usage(self.work).free < need << 30 and not (self.marks / "game").exists():
            raise Stop("space", f"{need} GB of free space are needed on the drive of the work folder")
        self.say("Python", sys.version.split()[0], "| Kerne", self.jobs, "| Days:", region, self.lang, "| PC-Fassung:", self.font, self.films)

    def download(self, url):
        self.say("Lade", url)
        for wait in (3, 10, 30, 0): # kurze Aussetzer im Netz sollen keinen langen Bau abbrechen
            data = io.BytesIO()
            try:
                with urllib.request.urlopen(url, timeout=60) as r:
                    total = int(r.headers.get("Content-Length") or 0)
                    while chunk := r.read(1 << 18):
                        data.write(chunk)
                        self.part(data.tell() / total * 0.8 if total else 0.4)
                if total and data.tell() != total:
                    raise OSError(f"{data.tell()} of {total} bytes")
                return data
            except (OSError, http.client.HTTPException) as e:
                if not wait or getattr(e, "code", 0) in (403, 404):
                    raise Stop("download", f"{url}: {e}")
                self.say("Netz:", e, "- neuer Versuch in", wait, "s")
                time.sleep(wait)

    def fetch(self, name, commit, to):
        mark = to / ".stand"
        if mark.exists() and mark.read_text() == commit:
            return
        url = f"{GITHUB}/{name}/archive/{commit}.zip"
        data = self.download(url)
        try:
            archive = zipfile.ZipFile(data)
        except zipfile.BadZipFile as e:
            raise Stop("download", f"{url}: {e}")
        if to.exists():
            shutil.rmtree(to)
        to.mkdir(parents=True)
        for m in archive.infolist():
            inner = m.filename.partition("/")[2]
            target = (to / inner).resolve()
            if not inner or m.is_dir() or to.resolve() not in target.parents:
                continue
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(archive.read(m))
        mark.write_text(commit)

    def sources(self):
        # erst khdays-port, dann in dessen Ordner external der Spielcode: so sucht ihn khdays-port auch selbst
        self.fetch("khdays-port", PORT, self.port)
        self.fetch("khdays-decomp", DECOMP, self.port / "external/khdays-decomp")
        # eigener Quellcode: nur Geaendertes kopieren, damit make Fertiges nicht noch einmal uebersetzt
        for f in REPO.rglob("*"):
            r = f.relative_to(REPO)
            if r.parts[0] in (".git", "build", "builder", "docs", "symbol") or "__pycache__" in r.parts or not f.is_file():
                continue
            to, data = self.src / r, f.read_bytes()
            if f.suffix in (".sh", ".mk"):
                data = data.replace(b"\r\n", b"\n")
            if not to.exists() or to.read_bytes() != data:
                to.parent.mkdir(parents=True, exist_ok=True)
                to.write_bytes(data)
        (self.src / "build/tmp").mkdir(parents=True, exist_ok=True)

    def prepare(self):
        began, usual = time.time(), 480
        stop = threading.Event()

        def clock():  # prepare3ds.py meldet nichts zwischendurch: Schaetzung nach der Zeit
            while not stop.wait(3):
                self.part(min(0.97, (time.time() - began) / usual))
        t = threading.Thread(target=clock, daemon=True)
        t.start()
        try:
            self.tool("prepare3ds")
        finally:
            stop.set()
            t.join()

    def make(self, *args, watch=None):
        self.run(MSYS / "make.exe", *args, f"-j{self.jobs}", watch=watch)

    def game(self):
        def watch(line):
            if m := re.match(r"Spielcode (\d+) von (\d+)", line):
                self.part(int(m[1]) / int(m[2]))
        # einzelne Dateien der Dekompilierung uebersetzen nicht; das Spiel braucht sie nicht, link.sh meldet Fehlendes
        self.tool("compile_game", watch=watch)

    def convert_figures(self):
        self.kh2.mkdir(parents=True, exist_ok=True)
        self.tool("kh2_pack", self.iso, self.kh2)
        self.part(0.3)
        self.tool("kh2_cast", self.iso, self.rom, self.kh2)
        self.part(0.8)
        self.tool("roxas_twin", self.kh2)
        self.tool("kh2_mouths", self.kh2 / "graphics")

    def convert_menus(self):
        self.kh2.mkdir(parents=True, exist_ok=True)
        font = self.src / "build/kh2font"
        lang = self.kh2_lang
        self.run(sys.executable, self.port / "installer/collection_archive.py", self.font.with_suffix(""), font, self.exe,
                 f"msg/{lang}/fontinfo.bar", f"msg/{lang}/fontimage.bar", f"menu/{lang}/save.2ld")
        if not (font / f"original/msg/{lang}/fontinfo.bar").exists():
            raise Stop("pc", f"kh2_first of this PC version has no KH2 font for this language (msg/{lang})")
        self.part(0.1)
        self.tool("kh2_ui", self.iso, self.rom, font, self.ff, self.kh2)
        self.part(0.4)
        self.tool("kh2_text", self.rom, font, self.ff, self.kh2)
        self.part(0.7)
        self.tool("title_hd", self.mare, self.ff, self.kh2)
        self.part(0.85)
        self.tool("kh_faces", self.rom, self.kh2)
        self.tool("kh2_tones", self.iso, self.kh2 / "klang", "0:menu0", "2:menu1", "3:menu2", "4:menu3", "1:menu4", "5:menu5")

    def convert_videos(self):
        def watch(line):
            if m := re.match(r"Video (\d+) von (\d+)", line):
                self.part(int(m[1]) / int(m[2]) * 0.95)
        video = self.sd / "video"
        self.tool("scene_table", self.rom, "build/scenes.inc", self.ff, self.films, video, watch=watch)
        self.tool("voices", self.ff, self.films, video)
        self.tool("subtitles", self.mare, video)
        self.tool("film_ends", self.ff, video)

    def runtime(self):
        ends = self.src / "build/film_ends.inc"
        if not self.videos:
            ends.unlink(missing_ok=True)
        old, new = self.marks / "film_ends", ends.read_text() if ends.exists() else ""
        if not old.exists() or old.read_text() != new:  # make kennt diese Abhaengigkeit nicht
            (self.src / "build/rt/video.c.o").unlink(missing_ok=True)
        self.tool("scene_table", self.rom, "build/scenes.inc")
        self.tool("port_sources")
        self.part(0.1)
        self.make("-f", "runtime.mk")
        old.write_text(new)
        self.part(0.7)
        (self.src / "build/symbol.png").unlink(missing_ok=True)
        if self.figures or self.menus:
            self.own_banner("build/symbol.png")
        made = self.src / "build/khdays.3dsx"
        made.unlink(missing_ok=True)
        self.run(MSYS / "sh.exe", "link.sh")
        if not made.exists():
            raise Stop("build", "link.sh did not produce khdays.3dsx")

    def own_banner(self, to):
        """Banner oder Symbol mit Roxas aus der eigenen ISO, der Schriftzug aus der PC-Fassung, wenn sie da ist"""
        self.tool("banner_own", self.iso, self.mare or "-", self.ff if self.mare else "-", to)

    def installable(self):
        """CIA fuer das HOME-Menue; die Spieldaten bleiben im Ordner 3ds/khdays"""
        url, digest = MAKEROM
        exe, mark = self.work / "bin/makerom.exe", self.marks / "makerom"
        if not exe.exists() or not mark.exists() or mark.read_text() != digest + hashlib.sha256(exe.read_bytes()).hexdigest():
            data = self.download(url).getvalue()
            if hashlib.sha256(data).hexdigest() != digest:
                raise Stop("download", f"{url}: wrong checksum")
            exe.write_bytes(zipfile.ZipFile(io.BytesIO(data)).read("makerom.exe"))
            mark.write_text(digest + hashlib.sha256(exe.read_bytes()).hexdigest())
        self.part(0.4)
        made, to = self.src / "build/khdays.cia", self.work / "SD/cias/khdays.cia"
        made.unlink(missing_ok=True)
        if self.figures or self.menus:
            self.own_banner("build/banner.bnr")
        else:
            self.tool("plain_banner", "art/banner.png", "build/banner.bnr")
        self.env["MAKEROM"] = exe.as_posix()
        self.run(MSYS / "sh.exe", "cia.sh")
        if not made.exists():
            raise Stop("build", "cia.sh did not produce khdays.cia")
        to.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(made, to)
        (self.marks / "cia").write_text("")

    def finish(self):
        self.sd.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(self.src / "build/khdays.3dsx", self.sd / "khdays.3dsx")
        to = self.sd / "days.nds"
        if not to.exists() or to.stat().st_size != self.rom.stat().st_size:
            to.unlink(missing_ok=True)  # nie durch eine Verknuepfung in eine andere Datei schreiben
            shutil.copyfile(self.rom, to)
        elif to.read_bytes()[:512] != self.rom.open("rb").read(512):
            to.unlink(missing_ok=True)  # nie durch eine Verknuepfung in eine andere Datei schreiben
            shutil.copyfile(self.rom, to)
        # vorhandene Einstellungen bleiben, nur die Sprache folgt der Auswahl; Fehlendes ergaenzt der erste Start
        options = self.sd / "optionen.txt"
        old = options.read_text(encoding="utf-8", errors="replace").splitlines() if options.exists() else []
        lines = [f"sprache={dict(en=1, de=3)[self.lang]}   # Language: 1 English, 3 Deutsch"]
        own = [("combat", "kh2_kampf", 1, "KH2 combat: 1 on, 0 off"),
               ("abilities", "kh2_faehigkeiten", 1, "dodge roll, block, glide from the start: 1 on, 0 only with the panels of Days"),
               ("cloth", "stoff", 1, "coats and keychains swing: 0 off, 1 calm, 2 lively")]
        for key, name, on, help in own:
            if key in self.job:
                was = next((int(m[1]) for x in old if (m := re.match(rf"\s*{name}\s*=\s*(\d+)", x))), 0)
                lines.append(f"{name}={(was or on) if self.job[key] else 0}   # {help}")
        mine = "|".join(["sprache"] + [name for key, name, *_ in own if key in self.job])
        lines += [x for x in old if x.strip() and not re.match(rf"\s*({mine})\s*=", x)]
        options.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")

    def stamp(self, key):
        """Woraus ein Schritt gemacht ist; bleibt das gleich, ist er schon fertig"""
        def file(p):
            p = Path(p)
            return f"{p}|{p.stat().st_size}|{p.stat().st_mtime_ns}" if p.exists() else "-"
        code = lambda *names: hashlib.sha256(b"".join((self.src / "tools" / (n + ".py")).read_bytes() for n in names)).hexdigest()
        common, words = f"{PORT} {DECOMP} ", self.lang + " "
        return common + {
            "prepare": lambda: code("prepare3ds"),
            "game": lambda: code("prepare3ds") + hashlib.sha256((self.src / "game.mk").read_bytes() + (self.src / "compat/decomp_compat.h").read_bytes()).hexdigest(),
            "figures": lambda: code("kh2_pack", "kh2_cast", "kh2_mouths", "roxas_twin", "kh2_pairs", "kh2img", "skel") + file(self.iso) + file(self.rom),
            "menus": lambda: words + code("language", "kh2_ui", "kh2_text", "title_hd", "kh_faces", "kh2_tones", "kh2_seq", "l2d") + file(self.iso) + file(self.font) + file(self.mare) + file(self.rom),
            "videos": lambda: words + code("language", "scene_table", "video_pack", "voices", "subtitles", "film_ends") + file(self.mare) + str(self.films) + file(self.rom),
        }[key]()

    def drop(self, key):
        """Abgewaehltes aus einem frueheren Lauf wieder entfernen, nur Dateien, die dieser Builder selbst angelegt hat"""
        gone = {"figures": [self.kh2 / "graphics"], "videos": [self.sd / "video"],
                "menus": [self.kh2 / n for n in ("ui.bin", "text.bin", "titel.bin", "koepfe.bin", "klang")],
                "cia": [self.work / "SD/cias/khdays.cia"]}[key]
        if (self.marks / key).exists() or (self.marks / (key + ".begonnen")).exists():
            for g in gone:
                shutil.rmtree(g, ignore_errors=True) if g.is_dir() else g.unlink(missing_ok=True)
            for m in (key, key + ".begonnen"):
                (self.marks / m).unlink(missing_ok=True)

    def build(self):
        steps = [("check", 1, self.check), ("sources", 4, self.sources), ("prepare", 16, self.prepare), ("game", 50, self.game)]
        for key, weight, action in (("figures", 6, self.convert_figures), ("menus", 5, self.convert_menus), ("videos", 60, self.convert_videos)):
            if getattr(self, key):
                steps.append((key, weight, action))
            else:
                self.drop(key)
        steps.append(("runtime", 5, self.runtime))
        if self.cia:
            steps.append(("cia", 2, self.installable))
        else:
            self.drop("cia")
        steps.append(("finish", 2, self.finish))
        self.say("@plan", " ".join(f"{k}:{w}" for k, w, _ in steps))
        for key, _, action in steps:
            self.say("@schritt", key)
            began, mark = time.time(), self.marks / key
            if key in ("prepare", "game", "figures", "menus", "videos"):
                want = self.stamp(key)
                if mark.exists() and mark.read_text(encoding="utf-8") == want:
                    self.say("schon fertig")
                    continue
                mark.unlink(missing_ok=True)
                (self.marks / (key + ".begonnen")).write_text("")
                action()
                mark.write_text(want, encoding="utf-8")
            else:
                action()
            self.say(f"{key}: {time.time() - began:.0f} s")
        size = sum(f.stat().st_size for f in self.sd.rglob("*") if f.is_file())
        self.say(f"Fertig: {self.work / 'SD'} ({size >> 20} MB)")
        self.say("@fertig")


def main():
    job = json.loads(Path(sys.argv[1]).read_text(encoding="utf-8-sig"))
    if sys.version_info < (3, 12):
        raise SystemExit("Python 3.12 oder neuer")
    try:
        b = Builder(job)
    except Stop as e:
        print("@fehler", e.code, e, flush=True)
        return 2
    try:
        b.build()
        return 0
    except Stop as e:
        b.say("@fehler", e.code, e)
    except Exception as e:
        import traceback
        b.say(traceback.format_exc())
        b.say("@fehler", "build", f"{type(e).__name__}: {e}")
    return 1


if __name__ == "__main__":
    sys.exit(main())
