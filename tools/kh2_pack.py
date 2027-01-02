"""Legt die KH2-Figuren fuer den 3DS an: Modelle und Bewegungen aus der eigenen KH2-FM-ISO, Zuordnungen aus khdays-port.
python tools/kh2_pack.py <iso> <Zielordner .../3ds/khdays/kh2> [--stoff]"""
import re, shutil, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from kh2img import Kh2

PORT = Path(__file__).resolve().parents[2] / "khdays-port" / "tools" / "hd"
sys.path.insert(0, str(PORT))
import kh2_models as port  # noqa: E402  (MODELS, SAME_SETTINGS)

# Ohne Stoffsimulation stehen Kapuze (Knochen 101) und Kordeln (103, 220) waagerecht ab: fest angelegt
HOOD = b"\nds_pose rotate 0 80 0 101\nds_pose rotate 0 0 80 103\nds_pose rotate 0 0 80 220\n"

# Der Griff der Schluesselschwerter von Days liegt sonst im Handruecken statt in der Faust (Meter, im Rahmen der Waffe)
GRIP = b" grip 0.033 -0.045 -0.012"
HIDE_LEGS = b"\nhide kh2_2 kh2_5 kh2_6 kh2_14 kh2_15 from 99 to 45 fade 8\n"


# Roxas mit Oathkeeper und Oblivion: sein normales Modell statt des Modells mit Kapuze. Dessen Bewegungen (B_EX390.mset)
# gehen Knochen fuer Knochen darauf ueber; die Paare haben dieselbe Ruhelage und denselben Elternknochen.
# Der Mantel (22-94) haengt wie beim normalen Roxas: in B_EX390.mset steht er in der Kampfhaltung wie eine Glocke ab.
TWO_BLADES = """
own_skeleton B_EX390.mdlx
own_bone 0-21 0-21
own_bone 95-99 117-121
own_bone 107-158 122-173
own_bone 165-170 174-179
own_bone 224-275 195-246
own_bone 282-307 247-272
weapon ro_h_L 134 rotate 180 90 0
weapon ro_h_R 251 rotate 180 90 0
weapon_by ro_h_L 95 149 at 0
weapon_by ro_h_R 106 222 at 0
ds_pose 1002 135-156 252-273
"""


def two_blades():
    """bones.txt und motions.txt der Figur roxas_bf aus den Vorlagen beider Figuren"""
    base = port.SETTINGS / "graphics/ba/ch"
    read = lambda folder, name: next(f for f in (base / folder).rglob(name)).read_text(encoding="utf-8").splitlines()
    normal, twin = read("ro", "roxas_b*.motions.txt"), read("r2", "roxas_bf*.motions.txt")
    keep = [l for l in twin if l.split(" ")[0] not in ("skeleton", "bone", "ik", "weapon", "carry", "ds_pose", "#", "")]
    keep += [l for l in normal if l.split(" ")[0] in ("skeleton", "bone", "ik", "face")]
    bones = "\n".join(read("ro", "roxas_b*.bones.txt")) + "\n"
    return bones.encode(), ("\n".join(keep) + TWO_BLADES).encode() + HOOD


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
        twin = folder.startswith("graphics/ba/ch/r2/def")
        if twin:
            files[name + ".mdlx"], files["B_EX390.mdlx"] = kh2.get("obj/N_EX830.mdlx"), kh2.get("obj/B_EX390.mdlx")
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
        if twin:
            files[name + ".bones.txt"], files[name + ".motions.txt"] = two_blades()
        if (motions := files.get(name + ".motions.txt")) is not None:
            files[name + ".motions.txt"] = re.sub(rb"(?m)^(weapon ro_w_tg_R \d+ rotate 0 -90 90)[ \t]*(?=\r?$)", rb"\1" + GRIP, motions)
        for n, data in files.items():
            (to / n).write_bytes(data)
            total += len(data)
    print(total // 1024, "KB nach", target)


if __name__ == "__main__":
    main()
