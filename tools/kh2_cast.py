"""Gegner und Figuren aus Days und ihre Gegenstuecke in KH2; schreibt Modell und Zuordnung (bones.txt).
python tools/kh2_cast.py <iso> <nds> <Zielordner .../3ds/khdays/kh2> [Name-in-Days]..."""
import pickle, struct, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from kh2img import Kh2  # noqa: E402
import kh2_pairs, skel  # noqa: E402

# Ellbogen und Haende genau dort, wo Days sie hat: Gegenstaende der Szenen (Axels Eis) haben eine eigene Bahn dorthin
HANDS = ("e_axe_hb",)

# KH2-Modell -> (Teile, die wegfallen: Waffen, die Days selbst zeichnet; Massstab oder None: nach der Hoehe des Halses; Namen in Days)
CAST = {
    # Gegner
    "M_EX020": ((), None, "shadow B_shadow"),
    "M_EX010": ((), None, "007"),
    "M_EX420": ((), None, "n_shadow"),
    "M_EX990": ((), None, "050"),
    "M_EX920": ((3, 4), None, "051"),
    # Organisation XIII
    "B_EX170": ((), 1, "e_xem_hb xemnas xemnas_h"),
    "B_EX140": (range(9, 25), 1, "e_xig_hb r_xig_hb r_xig_lb xigbar xigbar_h"),
    "B_EX130": ("tex3", 1, "e_xal_hb r_xal_lb xaldin xaldin_h"),
    "N_CM040": ((3,), 1, "e_vex_hb r_vex_lb vexen vexen_h"),
    "N_CM020": ((3,), 1, "e_lex_hb r_lex_lb lexaeus lexaeus_h"),
    "N_CM030": ((), 1, "e_zex_hb r_zex_lb zexion zexion_h"),
    # 6 und 7: das zweite Gesicht der Raserei, KH2 zeigt immer nur eines der beiden
    "B_EX160": ((6, 7, *range(10, 15)), 1, "e_sai_hb r_sai_hb saix saix_h 016"),
    "B_EX110": ((3, 4), 1, "e_axe_hb r_axe_hb axel axel_h"),
    "B_EX120": ((3, 6), 1, "e_dem_hb r_dem_lb demyx demyx_h"),
    "B_EX150": (range(4, 9), 1, "e_lux_hb r_lux_lb luxord luxord_h"),
    "N_CM000": ((4,), 1, "e_mar_hb r_mer_lb marluxia marluxia_h"),
    "N_CM010": ((3, 4, 6, 7), 1, "e_lax_hb r_lar_lb larxene larxene_h"),
    # Freunde und Bewohner
    "N_EX621": ((), 1, "e_nam_hb"),
    "N_EX630": ((), 1, "e_diz_hb"),
    "P_EX200": ((), 1, "e_mic_hb mickey"),
    "P_EX020": ((), 1, "donald"),
    "P_EX030": ((), 1, "goofy"),
    "N_EX500_RTN": ((), 1, "e_hay_hb"),
    "N_EX510_RTN": ((), 1, "e_pen_hb"),
    "N_EX520_RTN": ((), 1, "e_ole_hb"),
    "N_EX760": ((), 1, "e_pet_hb"),
    "P_AL000": ((), 1, "e_ala_hb"),
    "N_AL040_RTN": ((), 1, "e_jas_hb"),
    "N_AL030_RTN": ((), 1, "e_abu_hb"),
    "H_AL030": ((), 1, "e_gen_hb"),
    "P_BB000": ((), 1, "e_bea_hb"),
    "N_BB010_RTN": ((), 1, "e_bel_hb"),
    "N_HE010_RTN": ((), 1, "e_her_hb"),
    "N_HE020_RTN": ((), 1, "e_phi_hb"),
    "P_NM000": ((), 1, "e_jac_hb"),
    "N_NM020_RTN": ((), 1, "e_fin_hb"),
}
# nur diese Datei: der Name kommt mehrfach vor
ONLY = {"016": "Ms/53.p#0"}
# in Days liegen dieselben Gelenke je nach Figur unter anderen Namen
SAME = {
    "root": ("Bip01",), "hips": ("Bip01_Pelvis", "Bip_pelvis", "Bone_pelvis", "Bone_Pelvis"),
    "spine": ("Bip01_Spine", "Bone_spine", "Bip_spine"), "spine1": ("Bip01_Spine1", "Bone_spine01", "Bip_spine01"), "spine2": ("Bip01_Spine2",),
    "neck": ("Bip01_Neck", "Bone_neck"), "head": ("Bip01_Head", "Bone_head", "Bip_head"),
    "thigh": ("Bip01_{}_Thigh", "Bone_{}_thigh", "Bip_{}_thigh"), "calf": ("Bip01_{}_Calf", "Bone_{}_calf", "Bip_{}_calf"),
    "foot": ("Bip01_{}_Foot", "Bone_{}_foot", "Bip_{}_foot"), "clavicle": ("Bip01_{}_Clavicle", "Bip_{}_kata"),
    "upper": ("Bip01_{}_UpperArm", "Bone_{}_UpperArm", "Bip_{}_UpperArm"), "fore": ("Bip01_{}_Forearm", "Bone_{}_Forearm", "Bip_{}_Forearm"),
    "hand": ("Bip01_{}_Hand", "Bone_{}_hand", "Bip_{}_hand"),
}


def strip(d, gone):
    """Das Modell ohne die genannten Teile"""
    d = bytearray(d)
    count = struct.unpack_from("<I", d, 4)[0]
    for i in range(count):
        kind, _, _, at, _ = struct.unpack_from("<HH4sII", d, 16 + 16 * i)
        if kind == 4:
            m = at + 0x90
            n = struct.unpack_from("<H", d, m + 0x1C)[0]
            parts = [bytes(d[m + 0x20 + 0x20 * k:m + 0x40 + 0x20 * k]) for k in range(n)]
            if gone == "tex3":
                gone = [k for k, p in enumerate(parts) if struct.unpack_from("<I", p, 4)[0] == 3]
            keep = [p for k, p in enumerate(parts) if k not in gone]
            struct.pack_into("<H", d, m + 0x1C, len(keep))
            d[m + 0x20:m + 0x20 + 0x20 * n] = b"".join(keep) + bytes(0x20 * (n - len(keep)))
            return bytes(d)
    raise SystemExit("kein Modell")


# Teile, die im Days-Modell stecken und stehen bleiben
KEEP = {"051": "sword_L sword_R saya_L saya_R"}


def bones(mdlx, nodes, scale, who):
    """bones.txt fuer das Modell auf den Knoten [(Name, Eltern, Ort)], None ohne passendes Skelett"""
    j = kh2_pairs.joints(mdlx)
    have = {n: t for n, _, t in nodes}

    def node(what, side=""):
        return next((n.format(side) for n in SAME[what] if n.format(side) in have), None)
    if j is None or node("hips") is None or "neck" not in j:
        return None
    at = skel.kh2_bones(mdlx)
    lines, limbs, aligned = [], [], []

    def pair(bone, what, side=""):
        n = node(what, side)
        if n:
            lines.append(f"kh2_{bone} {n}")
        return n
    pair(0, "root")
    # die Huefte dreht sich mit dem Gelenk, an dem in Days die Beine haengen (oft die untere Wirbelsaeule)
    leg = next((nodes[p][0] for n, p, _ in nodes if n == node("thigh", "L") and p >= 0), None)
    low = leg if leg and leg == node("spine") and node("spine1") else None
    if low:
        lines.append(f"kh2_{j['hips']} {low}")
    else:
        pair(j["hips"], "hips")
    mid = [b for b, _ in j["spine"][1:-1]] or [j["spine"][-1][0]]
    if j["root"] == 0 and j["hips"] > 60:  # das Skelett beginnt an der Brust
        lines.pop(0)
    spines = [w for w in ("spine", "spine1", "spine2") if node(w) and node(w) != low]
    for b, w in zip(mid[-len(spines):], spines[-len(mid):]):
        pair(b, w)
    pair(j["neck"][0][0], "neck")
    pair(j["neck"][min(1, len(j["neck"]) - 1)][0], "head") if len(j["neck"]) > 1 else None
    for s in "LR":
        pair(j[s + "thigh"], "thigh", s), pair(j[s + "calf"], "calf", s)
        if pair(j[s + "foot"], "foot", s):
            limbs.append(f"ik kh2_{j[s + 'thigh']} kh2_{j[s + 'calf']} kh2_{j[s + 'foot']} exact")
            aligned.append(f"align kh2_{j[s + 'foot']} foot")
        arm = j[s + "arm"]
        hand = arm[5] if len(arm) >= 6 and abs(arm[5][1] - arm[3][1]) < 0.5 else arm[3] if len(arm) > 3 else None
        pair(arm[0][0], "clavicle", s), pair(arm[1][0], "upper", s), pair(arm[2][0], "fore", s)
        if hand and pair(hand[0], "hand", s):
            limbs.append(f"ik kh2_{arm[1][0]} kh2_{arm[2][0]} kh2_{hand[0]}")
            aligned.append(f"align kh2_{hand[0]} hand")
            if who.split()[-1] in HANDS:
                aligned += [f"place kh2_{arm[2][0]}", f"place kh2_{hand[0]}"]
    if scale is None:
        n = node("neck") or node("upper", "L")
        k = j["neck"][0][0] if node("neck") else j["Larm"][1][0]
        scale = round(have[n][1] / (at[k][1][1] / 100), 3)
    head = [f"# {who}; erzeugt von tools/kh2_cast.py", "switch kh2_models", "pose_degrees 5"]
    if abs(scale - 1) > 0.04:
        head.append(f"scale {scale}")
    if who.split()[-1] in KEEP:
        head.append("keep " + KEEP[who.split()[-1]])
    if who.split()[0] == "B_EX160": # Saix: seine Haare haengen in der Kapuze, die Spitzen kaemen darunter wieder heraus
        aligned.append("hide kh2_179 kh2_180 kh2_216 kh2_217 kh2_221 kh2_222 kh2_275 kh2_276 kh2_280 kh2_281")
    return "\n".join(head + lines + limbs + aligned) + "\n"


def rest_pose(kh2, model, count):
    """Ein mset mit nur einer Bewegung: die ruhige Haltung der Figur, None ohne passende"""
    for name in (model + "_MEMO", model, model + "_BTL"):
        if kh2.has("obj/" + name + ".mset") is None:
            continue
        d = kh2.get("obj/" + name + ".mset")
        for i in range(struct.unpack_from("<I", d, 4)[0]):
            kind, flag, tag, at, size = struct.unpack_from("<HH4sII", d, 16 + 16 * i)
            if kind != 17 or not size:
                continue
            motion = next((struct.unpack_from("<I", d, at + 24 + 16 * k)[0] for k in range(struct.unpack_from("<I", d, at + 4)[0])
                           if struct.unpack_from("<H", d, at + 16 + 16 * k)[0] == 9), None)
            if motion is None or struct.unpack_from("<I", d, at + motion + 0x90)[0] or \
                    struct.unpack_from("<H", d, at + motion + 0xA0)[0] != count:
                continue
            return d[:4] + struct.pack("<I", 1) + d[8:16] + struct.pack("<HH4sII", kind, flag, tag, 32, size) + d[at:at + size]
    return None


def loose(mdlx, text):
    """Knochen, die kein Days-Gelenk fuehrt (Kapuze, Kordeln, Haare, Finger), ohne Mantelschoss und Beine"""
    at = skel.kh2_bones(mdlx)
    led = {int(w[0][4:]): w[1] for w in (z.split() for z in text.splitlines()) if len(w) == 2 and w[0].startswith("kh2_")}
    above = set()
    for b in led:
        while b >= 0:
            above.add(b)
            b = at[b][0]
    good = [n for w in ("spine", "spine1", "spine2", "neck", "head") for n in SAME[w]] + \
        [n.format(s) for n in SAME["hand"] for s in "LR"]
    # haengen die Beine in Days an der Wirbelsaeule, fuehrt sie hier die Huefte: ihr Mantelschoss ist nicht lose
    hips = (kh2_pairs.joints(mdlx) or {}).get("hips")
    if hips in led:
        good = [n for n in good if n != led[hips]]
    out = []
    for i in range(len(at)):
        p = i
        while p >= 0 and p not in led:
            p = at[p][0]
        if i not in above and p >= 0 and led[p] in good:
            out.append(i)
    return out


def spans(n):
    out = []
    for i in n:
        if out and out[-1][1] == i - 1:
            out[-1][1] = i
        else:
            out.append([i, i])
    return " ".join(f"{a}-{b}" for a, b in out)


def days_models(nds, cache=None):
    if cache and cache.exists():
        return pickle.loads(cache.read_bytes())
    out = {}
    for p, b in skel.nds_files(nds):
        if not (p.startswith("ba/ch/") and "/def" in p or p.startswith(("Ms/", "mi/ch/"))):
            continue
        for sub, e in skel.entries(p, b):
            if p.startswith("Ms/") and sub not in ("", "#0"):
                continue
            for name, nodes, tris, scale in skel.ds_models(e):
                if len(nodes) >= 10:
                    out[(p + sub, name)] = (nodes, tris, scale)
    if cache:
        cache.write_bytes(pickle.dumps(out))
    return out


def write(kh2, days, target, wanted=()):
    total = 0
    for model, (gone, scale, names) in CAST.items():
        hits = [(p, n) for p, n in sorted(days) if n in names.split() and ONLY.get(n, p) == p and (not wanted or n in wanted)]
        if not hits:
            if not wanted:
                print("nicht in Days:", names)
            continue
        if kh2.has("obj/" + model + ".mdlx") is None:
            print("fehlt in der ISO:", model)
            continue
        mdlx = kh2.get("obj/" + model + ".mdlx")
        data = strip(mdlx, gone) if gone else mdlx
        rest = None if model.startswith("M_") else rest_pose(kh2, model, len(skel.kh2_bones(mdlx)))
        for path, name in hits:
            text = bones(mdlx, days[(path, name)][0], scale, f"{model} als {name}")
            if text is None:
                print("kein passendes Skelett:", model, "->", path, name)
                continue
            to = target / "graphics" / path / "mdl"
            to.mkdir(parents=True, exist_ok=True)
            (to / (name + ".mdlx")).write_bytes(data)
            (to / (name + ".bones.txt")).write_text(text, encoding="utf-8", newline="\n")
            total += len(data)
            if rest:
                (to / (name + ".mset")).write_bytes(rest)
                (to / (name + ".motions.txt")).write_text(
                    f"# Haltung der losen Teile aus KH2; erzeugt von tools/kh2_cast.py\nmset {name}.mset own\n"
                    f"ds_pose 0 {spans(loose(mdlx, text))}\n", encoding="utf-8", newline="\n")
    print(total // 1024, "KB Gegner und Figuren nach", target)


if __name__ == "__main__":
    write(Kh2(sys.argv[1]), days_models(Path(sys.argv[2]).read_bytes(), Path(__file__).resolve().parents[1] / "build" / "nodes.pkl"),
          Path(sys.argv[3]), sys.argv[4:])
