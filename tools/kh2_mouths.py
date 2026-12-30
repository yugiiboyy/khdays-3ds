"""Mundbewegung beim Sprechen: schaltet in <Figur>.motions.txt die Sprechfolge 33 ein, die in der eigenen KH2-Datei steckt,
und nennt die Bildnummern des Sprechers im Textfenster von Days.  python tools/kh2_mouths.py <Ordner kh2/graphics> ..."""
import re, struct, sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
# Gruppe (Name im Textfenster) -> Dateien
WHO = {0: "e_ala_hb", 1: "e_axe_hb r_axe_hb axel axel_h", 4: "e_bel_hb", 9: "e_dem_hb r_dem_lb demyx demyx_h", 10: "e_diz_hb",
       18: "e_hay_hb", 20: "e_her_hb", 23: "e_jas_hb", 24: "e_lax_hb r_lar_lb larxene larxene_h",
       25: "e_lex_hb r_lex_lb lexaeus lexaeus_h", 28: "e_lux_hb r_lux_lb luxord luxord_h", 29: "e_mar_hb r_mer_lb marluxia marluxia_h",
       33: "e_nam_hb", 34: "e_ole_hb", 35: "e_pen_hb", 37: "e_phi_hb", 40: "e_sai_hb r_sai_hb saix saix_h 016",
       46: "e_vex_hb r_vex_lb vexen vexen_h", 47: "e_xal_hb r_xal_lb xaldin xaldin_h", 48: "e_xem_hb xemnas xemnas_h",
       49: "e_xig_hb r_xig_hb r_xig_lb xigbar xigbar_h", 51: "e_zex_hb r_zex_lb zexion zexion_h"}


def portraits():
    src = (HERE.parent / "khdays-port/external/khdays-decomp/src/overlays/scenes/ov002_field/data/ov002_panel_groups.c").read_text()
    pairs = [0] + [int(x) for x in re.findall(r"\d+", src[src.index("data_ov002_0207deba[357]"):].split("{", 1)[1].split("}")[0])]
    out = {}
    for i, g in zip(pairs[::2], pairs[1::2]):
        out.setdefault(g, []).append(i)
    return out


def talks(d):
    i = -1
    while (i := d.find(b"TEXA", i + 1)) >= 0:
        b = i + 8
        first, last = struct.unpack_from("<2H", d, b + 8)
        if first <= 33 <= last and struct.unpack_from("<H", d, b + struct.unpack_from("<I", d, b + 24)[0] + 2 * (33 - first))[0]:
            return True
    return False


def main():
    numbers = portraits()
    who = {n: g for g, names in WHO.items() for n in names.split()}
    for root in map(Path, sys.argv[1:]):
        done, no = 0, []
        for f in sorted(root.rglob("*.mdlx")):
            g = who.get(f.stem)
            if g is None:
                continue
            if not talks(f.read_bytes()):
                no.append(f.stem)
                continue
            t = f.with_suffix("").with_suffix(".motions.txt") if "." not in f.stem else f.parent / (f.stem + ".motions.txt")
            old = t.read_text(encoding="utf-8") if t.exists() else ""
            keep = "\n".join(x for x in old.splitlines() if not x.startswith(("face talk", "face speaker")))
            t.write_text((keep + "\n" if keep else "") + "face talk 33\nface speaker " + " ".join(map(str, numbers[g])) + "\n",
                         encoding="utf-8", newline="\n")
            done += 1
        print(root, done, "Dateien;", "ohne Sprechfolge:", no)


if __name__ == "__main__":
    main()
