"""Wandelt einen eigenen Film fuer den Player des Ports um (source/video.c).
python tools/video_pack.py <ffmpeg> <Film> <Ton oder -> <Ziel.khv>   (.PAM: Ton vorher mit tools/pam_audio.py)
Aufbau: "KHV1", Breite, Hoehe, Bilder, Bildrate Zaehler, Nenner, Tonrate, Tonblock (je u32); dann Stuecke
u32 Laenge | Bit 31 fuer Ton: JPEG-Bild oder IMA-ADPCM-Block (stereo, wie in WAV). Ton laeuft rund 0,4 s voraus."""
import struct, subprocess, sys, tempfile
from pathlib import Path

W, H, RATE, BLOCK = 400, 224, 48000, 2048
ff, film, sound, target = sys.argv[1:5]
src = (["-f", "mpeg", "-skip_initial_bytes", "2048"] if film.lower().endswith(".pam") else []) + ["-i", film]
with tempfile.TemporaryDirectory(dir=Path(target).parent) as tmp:
    pics, wav = Path(tmp, "bild.mjpg"), Path(tmp, "ton.wav")
    run = lambda *a: subprocess.Popen([ff, "-y", "-v", "error", *a])
    jobs = [run(*src, "-an", "-vf", f"scale={W}:{H}:flags=lanczos,format=yuvj420p", "-r", "30000/1001", "-c:v", "mjpeg",
                "-q:v", "4", "-huffman", "optimal", "-f", "mjpeg", str(pics)),
            run(*(src if sound == "-" else ["-i", sound]), "-vn", "-ac", "2", "-ar", str(RATE), "-c:a", "adpcm_ima_wav",
                "-block_size", str(BLOCK), "-f", "wav", str(wav))]
    assert not any([j.wait() for j in jobs]), "ffmpeg meldet Fehler"
    d, w = pics.read_bytes(), wav.read_bytes()
starts, at = [], d.find(b"\xff\xd8\xff")
while at >= 0:
    starts.append(at)
    end = d.find(b"\xff\xd9", at)
    at = d.find(b"\xff\xd8\xff", end)
starts.append(len(d))
at = 12
while w[at:at + 4] != b"data":
    if w[at:at + 4] == b"fmt ":
        assert struct.unpack_from("<HHIIH", w, at + 8)[::4] == (0x11, BLOCK), "unerwartetes Tonformat"
    at += 8 + struct.unpack_from("<I", w, at + 4)[0]
size = min(struct.unpack_from("<I", w, at + 4)[0], len(w) - at - 8)
blocks = [w[at + 8 + i:at + 8 + i + BLOCK] for i in range(0, size - BLOCK + 1, BLOCK)]
per, n, frames = (BLOCK - 8) + 1, 0, len(starts) - 1
with open(target, "wb") as out:
    out.write(b"KHV1" + struct.pack("<7I", W, H, frames, 30000, 1001, RATE, BLOCK))
    for i in range(frames):
        while n < len(blocks) and n * per / RATE < i * 1001 / 30000 + 0.4:
            out.write(struct.pack("<I", BLOCK | 1 << 31) + blocks[n])
            n += 1
        pic = d[starts[i]:starts[i + 1]]
        out.write(struct.pack("<I", len(pic)) + pic)
    print(target, frames, "Bilder,", n, "von", len(blocks), "Tonbloecken, groesstes Bild",
          max(b - a for a, b in zip(starts, starts[1:])) // 1024, "KB,", out.tell() >> 20, "MB")
