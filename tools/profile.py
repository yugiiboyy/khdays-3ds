"""Stichproben des Hauptkerns ueber Azahars GDB-Anschluss: python tools/profile.py [sekunden] [ab-sekunde]
Haelt den Emulator immer wieder kurz an, liest pc/lr und zaehlt Funktionen. Vorher use_gdbstub=true setzen (macht run_profile.ps1)."""
import bisect, collections, socket, subprocess, sys, time
seconds = float(sys.argv[1]) if len(sys.argv) > 1 else 20
wait = float(sys.argv[2]) if len(sys.argv) > 2 else 25
nm = subprocess.run(["C:/devkitPro/devkitARM/bin/arm-none-eabi-nm.exe", "-n", "build/khdays.elf"], capture_output=True, text=True).stdout
syms = [(int(l.split()[0], 16), l.split()[2]) for l in nm.splitlines() if len(l.split()) == 3 and l.split()[1] in "tTwW" and not l.split()[2].startswith("$")]
at = [a for a, _ in syms]
name = lambda pc: syms[bisect.bisect_right(at, pc) - 1][1] if 0x100000 <= pc < 0x900000 else hex(pc)
def packet(s, body):
    s.sendall(b"$" + body + b"#%02x" % (sum(body) & 255))
def answer(s):
    data = b""
    while True:
        c = s.recv(1)
        if c == b"$": break
        if not c: raise SystemExit("Verbindung zu")
    while True:
        c = s.recv(1)
        if c == b"#": break
        data += c
    s.recv(2); s.sendall(b"+"); return data
for _ in range(60):
    try: s = socket.create_connection(("127.0.0.1", 24689), 2); break
    except OSError: time.sleep(0.5)
s.settimeout(5)
packet(s, b"?"); answer(s)
packet(s, b"qfThreadInfo"); print("Threads", answer(s))
packet(s, b"c"); time.sleep(wait)
count, callers, n, end = collections.defaultdict(collections.Counter), collections.defaultdict(collections.Counter), 0, time.time() + seconds
threads = None
while time.time() < end:
    time.sleep(0.013); s.sendall(b"\x03")
    answer(s)
    if threads is None:
        packet(s, b"qfThreadInfo"); threads = answer(s)[1:].split(b","); print("Threads", threads)
    for t in threads:
        packet(s, b"Hg" + t); ok = answer(s)
        packet(s, b"g"); r = answer(s)
        if len(r) < 128: continue
        reg = [int.from_bytes(bytes.fromhex(r[i * 8:i * 8 + 8].decode()), "little") for i in range(16)]
        count[t][name(reg[15])] += 1; callers[t][name(reg[15]) + " < " + name(reg[14])] += 1
    n += 1
    packet(s, b"c")
print(n, "Stichproben")
for t in threads:
    print("== Faden", t.decode(), len(count[t]), "verschiedene")
    for k, v in count[t].most_common(40 if len(count[t]) > 20 else 4): print("%5.1f %% %s" % (100 * v / n, k))
    if len(count[t]) > 20:
        print("-- mit Aufrufer")
        for k, v in callers[t].most_common(25): print("%5.1f %% %s" % (100 * v / n, k))
packet(s, b"D")
