"""Fernsteuerung des Spiels in Azahar.
  python tools/play.py start                      Emulator starten (haelt beim ersten Bild an)
  python tools/play.py do "w:600 A w:30 up:40"    Schritte spielen, dann Bild nach build/live.png
  python tools/play.py do "..." 4                 dazu 4 Zwischenbilder
  python tools/play.py stop                       genau diesen Emulator beenden
Schritte: Taste (4 Bilder druecken, 12 warten), Taste:dauer, A+up:20, w:warten, t:x,y (Beruehrung), n*(…) wiederholt."""
import glob, os, re, subprocess, sys, time
APP = os.environ.get("AZAHAR", os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../azahar")).replace("\\", "/") + "/" + {"": "app/azahar-windows-msvc-2127.1.1", "3": "app3/azahar"}.get(os.environ.get("ZWEI", ""), "app2/azahar") # ZWEI=1: die zweite Kopie, ZWEI=3: die dritte
SD = APP + "/user/sdmc/3ds/khdays"; B = SD + "/bilder"
HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); PID = HERE + "/build/live" + os.environ.get("ZWEI", "") + ".pid"
KEYS = dict(ZL=1 << 14, ZR=1 << 15, A=1, B=2, select=4, start=8, right=16, left=32, up=64, down=128, R=256, L=512, X=1024, Y=2048,
            cr=1 << 24, cl=1 << 25, cu=1 << 26, cd=1 << 27, sr=1 << 28, sl=1 << 29, su=1 << 30, sd=1 << 31) # C-Stick, Circle Pad
def running(pid):
    out = subprocess.run(["tasklist", "/FI", f"PID eq {pid}", "/FO", "CSV", "/NH"], capture_output=True, text=True, errors="replace").stdout
    return "azahar" in out.lower()
def done():
    try: return open(B + "/fertig.txt").read().split()
    except OSError: return None
def wait(number, seconds):
    end = time.time() + seconds
    while time.time() < end:
        d = done()
        if d and len(d) == 2 and int(d[0]) == number: return int(d[1])
        if not running(int(open(PID).read())): print("Emulator ist beendet"); break
        time.sleep(0.1)
    print("keine Rueckmeldung"); return None
def log(n=6):
    print("".join(l for l in open(SD + "/log.txt", encoding="utf-8", errors="replace").readlines()[-n:]), end="")
cmd = sys.argv[1]
if cmd == "start":
    if os.path.exists(PID) and running(int(open(PID).read())): sys.exit("Azahar laeuft schon")
    for f in glob.glob(B + "/*.raw") + [B + "/fertig.txt", B + "/befehl.txt", B + "/tasten.txt", SD + "/log.txt", B + "/tag.txt"]:
        if os.path.exists(f): os.remove(f)
    open(B + "/an.txt", "w").write("1 0 1\n")
    if len(sys.argv) > 2: open(B + "/tag.txt", "w").write(" ".join(sys.argv[2:]) + "\n") # Tag [Mission Skript]
    p = subprocess.Popen([APP + "/azahar.exe", os.environ.get("PROG", HERE + "/build/khdays.3dsx")], cwd=APP, creationflags=0x8 | 0x200,
                         stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    open(PID, "w").write(str(p.pid)); print("Bild", wait(0, 40)); log()
elif cmd == "stop":
    pid = int(open(PID).read())
    if running(pid): subprocess.run(["taskkill", "/PID", str(pid), "/F"], capture_output=True)
    for _ in range(100): # unter Last dauert das Beenden: erst dann darf der naechste Start kommen
        if not running(pid): break
        time.sleep(0.1)
    print("beendet")
elif cmd == "do":
    text = sys.argv[2]
    while (m := re.search(r"(\d+)\*\(([^()]*)\)", text)): text = text[:m.start()] + " ".join([m[2]] * int(m[1])) + text[m.end():]
    at, steps = 0, []
    for t in text.split():
        name, _, arg = t.partition(":")
        if name == "w": at += int(arg)
        elif name == "t": x, y = arg.split(","); steps.append(f"{at} {1 << 20:x} 6 {x} {y}"); at += 18
        else:
            steps.append(f"{at} {sum(KEYS[k] for k in name.split('+')):x} {arg or 4}"); at += int(arg) if arg else 16
    shots = int(sys.argv[3]) if len(sys.argv) > 3 else 0
    for f in glob.glob(B + "/*.raw"):
        if not f.endswith("ton.raw"): os.remove(f) # die Tonaufnahme laeuft weiter
    number = int(done()[0]) + 1; total = at + 2
    open(B + "/befehl.tmp", "w", newline="\n").write(f"{number} {total} {total // (shots + 1) if shots else 0}\n" + "\n".join(steps) + "\n")
    for _ in range(100): # der Emulator liest die Datei zwischendurch
        try: os.replace(B + "/befehl.tmp", B + "/befehl.txt"); break
        except PermissionError: time.sleep(0.01)
    print("Bild", wait(number, int(os.environ.get("GEDULD", 50)))); log(4)
    subprocess.run([sys.executable, HERE + "/tools/show_frames.py", HERE + "/build/" + (sys.argv[4] if len(sys.argv) > 4 else "live") + ".png", str(shots + 1)])
