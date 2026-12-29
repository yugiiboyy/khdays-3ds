"""Legt die KH2-Figuren fuer den 3DS an: Modelle und Bewegungen aus der eigenen KH2-FM-ISO, Zuordnungen aus khdays-port.
python tools/kh2_pack.py <iso> <Zielordner .../3ds/khdays/kh2> [--stoff]"""
import shutil, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from kh2img import Kh2

PORT = Path(__file__).resolve().parents[2] / "khdays-port" / "tools" / "hd"
sys.path.insert(0, str(PORT))
import kh2_models as port  # noqa: E402  (MODELS, SAME_SETTINGS)

# Ohne Stoffsimulation stehen Kapuze (Knochen 101) und Kordeln (103, 220) waagerecht ab: fest angelegt
HOOD = b"\nds_pose rotate 0 80 0 101\nds_pose rotate 0 0 80 103\nds_pose rotate 0 0 80 220\n"

HIDE_LEGS = b"\nhide kh2_2 kh2_5 kh2_6 kh2_14 kh2_15 from 99 to 45 fade 8\n"


def main():
    kh2, target, cloth = Kh2(sys.argv[1]), Path(sys.argv[2]), "--stoff" in sys.argv
    total = 0
    for folder, name, model, others in port.MODELS:
        if kh2.has("obj/" + model) is None:
            print("fehlt in der ISO:", model, "->", name, "bleibt wie in Days")
            continue
        to = target / folder
        to.mkdir(parents=True, exist_ok=True)
        files = {name + ".mdlx": kh2.get("obj/" + model)}
        for o in others:
            files[o] = kh2.get("obj/" + o)
        source, base = port.SAME_SETTINGS.get((folder, name), (folder, name))
        for kind in ("bones", "motions", "secondary"):
            text = port.SETTINGS / source / f"{base}.{kind}.txt"
            own = port.SETTINGS / folder / f"{name}.{kind}.txt"
            text = own if own.exists() else text
            if text.exists() and (cloth or kind != "secondary"):
                files[f"{name}.{kind}.txt"] = text.read_bytes()
                if kind == "motions" and model == "N_EX830.mdlx" and not cloth:
                    files[f"{name}.{kind}.txt"] += HOOD
                if kind == "secondary":
                    files[port.PRESETS.name] = port.PRESETS.read_bytes()
        if name == "e_roh_hb":  # Beine unter dem geschlossenen Mantel ausblenden, wie bei e_rox_hb (gleiche Knochennummern)
            files[name + ".bones.txt"] += HIDE_LEGS
        for n, data in files.items():
            (to / n).write_bytes(data)
            total += len(data)
    print(total // 1024, "KB nach", target)


if __name__ == "__main__":
    main()
