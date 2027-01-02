"""Bereitet den Spielcode fuer den New 3DS vor.

Nutzt die Reparaturen aus khdays-port (port/tools/prepare.py, MIT) und zweigt vor deren 64-Bit-Umschreibung ab:
auf dem 3DS sind Zeiger wie auf dem DS 4 Byte gross. Der DS-Speicher liegt um 0x08000000 verschoben im Heap-Bereich
des 3DS (siehe host_address).

Aufruf: python tools/prepare3ds.py     Ergebnis: build/gen
"""
import collections
import inspect
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parents[1]
PORT = HERE.parent / "khdays-port"
OUT = HERE / "build" / "gen"
sys.path.insert(0, str(PORT / "port" / "tools"))
import prepare  # noqa: E402
import abi_repair  # noqa: E402


def faster():
    """Zwei Stellen aus khdays-port mit demselben Ergebnis, aber in Sekunden statt Minuten: pad_short_calls durchsucht fuer jede
    Funktion alle Dateien; hier sagt ein Verzeichnis, in welchen Dateien ihr Name vor einer Klammer steht."""
    code = inspect.getsource(abi_repair.pad_short_calls)
    for old, new in (
            ("    for name in sorted(defined_in):\n", """    used = collections.defaultdict(list)
    for rel, text in texts.items():
        for word in set(re.findall(r"(?<!\\w)([A-Za-z_]\\w*)\\s*\\(", text)):
            used[word].append(rel)
    for name in sorted(defined_in):
"""),
            ("        for rel, text in texts.items():\n            if name not in text or not pattern.search(text):\n                continue\n",
             "        for rel in used[name]:\n            text = texts[rel]\n")):
        if code.count(old) != 1:
            return  # eine andere Fassung von khdays-port: dann eben langsam
        code = code.replace(old, new)
    exec(compile(code, abi_repair.__file__, "exec"), abi_repair.__dict__)
    for module in (prepare, prepare.abi_repair if hasattr(prepare, "abi_repair") else prepare):
        if hasattr(module, "pad_short_calls"):
            module.pad_short_calls = abi_repair.pad_short_calls

    parts = re.compile(r"""(["'])(?:\\[\s\S]|(?!\1)[^\\\n])*(?:\1|\n|\\?\Z)|/\*[\s\S]*?(?:\*/|\Z)|//[^\n]*|[{}]""")

    def brace_depths(text):
        changes, depth = [(0, 0)], 0
        for m in parts.finditer(text):
            c = m[0]
            if c == "{" or c == "}":
                depth += 1 if c == "{" else -1
                changes.append((m.end(), depth))
        return changes
    prepare.brace_depths = brace_depths


faster()

DELTA = 0x08000000
ENEMY_DS, ENEMY_HOST = 0x09000000, 0x0F100000


def host_address(a: int) -> int:
    """Wo eine DS-Adresse auf dem 3DS liegt. Kleine Zahlen (Overlay-Nummern, Groessen) bleiben, wie sie sind."""
    if ENEMY_DS <= a < 0x0A000000:
        return a - ENEMY_DS + ENEMY_HOST
    if 0x01FF8000 <= a < 0x08000000:
        return a + DELTA
    return a


class Captured(Exception):
    pass


captured = {}
real_dispatch = prepare.overlay_dispatch


def overlay_dispatch(modules, texts, module_of):
    thunks, files = real_dispatch(modules, texts, module_of)
    captured["thunks"] = thunks
    return thunks, files


def rewrite_game(out, sources, absolute, functions, dispatched):
    captured.update(sources=sources, absolute=absolute, functions=functions, dispatched=dispatched)
    raise Captured


def defined_functions(folders):
    names = set()
    for d in folders:
        for p in (PORT / "port" / d).rglob("*.c*"):
            text = prepare.strip_comments(p.read_text(encoding="utf-8", errors="replace"))
            names.update(re.findall(r"^(?!static\b|extern\b|typedef\b|#)[A-Za-z_][\w \t\*]*?\b(\w+)\s*\(", text, re.M))
    return names


# Leere Nachbarn der Modell-Eingriffe, siehe source/mods.c
MODEL_PARTS = {"khdays_texture_banks_draw_begin", "khdays_texture_banks_draw_end", "khdays_character_sprite_begin",
               "khdays_character_sprite_end"}


MODEL_HOOKS = {
    "01ffb8fc": "NNSi_G3dDrawInternal", "0202cf64": "Mover_ResolveFloor", "01fffe68": "Obj_CaptureSelectedJointMtx",
    "0208c868": "Ov025_RefreshMatchingMatrices", "0205a0bc": "Ov008_RefreshMatchingMatrices",
    "01ffc164": "NNSi_G3dFuncSbc_NODEDESC", "01ffc0d0": "NNSi_G3dFuncSbc_SHP",
    "02016320": "NNS_G3dGetResultMtx",
}


def select_hooks():
    """Behaelt nur Eingriffe, die der Kern des Ports braucht. PC-Extras (Menues, Mods, Netz, Skripte) entfallen."""
    core = defined_functions(["hal", "runtime/core", "runtime/display", "runtime/sound", "sound"])
    dropped = []
    captured["hooks"] = dict(prepare.HOOKS) # finish() holt sich daraus Figuren und Kamera wieder
    for table in (prepare.HOOKS, prepare.FILE_HOOKS):
        for key in list(table):
            need = set()
            for before, after in table[key]:
                need |= set(re.findall(r"\b(khdays_\w+)\s*\(", after)) - set(re.findall(r"\b(khdays_\w+)", before))
            need = {n for n in need if not n.startswith("khdays_models_")} # KH2-Figuren (runtime/mods)
            extra = need - core - MODEL_PARTS - {"khdays_io_load", "khdays_io_store", "khdays_io_plain", "khdays_io_cp", "khdays_abi_gap"}
            if extra:
                dropped.append(f"{key}\t{' '.join(sorted(extra))}")
                del table[key]
    prepare.UI_HOOKS.clear()
    prepare.role_scoped = lambda rel: False
    return dropped


LITERAL = re.compile(r"\b0[xX]0*([2567][0-9a-fA-F]{6})([uU]?[lL]?)\b")


def translate_literals(text: str, rel: str, report: list) -> str:
    """Feste DS-Adressen im C-Code. Nur dort, wo die Zahl zum Zeiger wird; der Rest kommt in den Bericht."""
    masked = re.sub(r"/\*.*?\*/|//[^\n]*", lambda m: " " * len(m[0]), text, flags=re.S)
    out, last = [], 0
    for m in LITERAL.finditer(masked):
        line_start = masked.rfind("\n", 0, m.start()) + 1
        line_end = masked.find("\n", m.end())
        before = masked[line_start:m.start()]
        value = int(m[1], 16)
        pointer = re.search(r"\*\s*(?:const\s*|volatile\s*)*\)\s*\(*\s*$", before)
        shared = 0x027E0000 <= value < 0x02800000
        if pointer or shared:
            out += [text[last : m.start()], f"KH_DS({m[0]})"]
            last = m.end()
        else:
            report.append(f"{rel}: {masked[line_start:line_end].strip()[:150]}")
    out.append(text[last:])
    return "".join(out)


HEADER_ADDRESS = re.compile(r"\b0[xX]0?(?:[24567][0-9a-fA-F]{6}|1[fF][fF][89a-fA-F][0-9a-fA-F]{3})\b")


def shifted_headers():
    """Kopien der Kopfdateien, deren feste DS-Adressen auf den verschobenen Speicher zeigen."""
    for origin, name in ((prepare.DECOMP / "include", "decomp"), (PORT / "port" / "compat" / "include", "port")):
        for p in origin.rglob("*"):
            if not p.is_file():
                continue
            text = p.read_text(encoding="utf-8", errors="replace")
            if name == "decomp" and p.parent.name in ("nitro", "game"):
                lines = []
                for line in text.split("\n"):
                    if not re.search(r"MASK|COMMAND|^\s*(\*|/\*)", line):
                        line = HEADER_ADDRESS.sub(lambda m: f"KH_DS({m[0]})", line)
                    lines.append(line)
                text = "\n".join(lines)
            text = re.sub(r'#include "(?:\.\./)+external/khdays-decomp/include/([^"]+)"', r"#include_next <\1>", text)
            put(OUT / "include" / name / p.relative_to(origin), text)


# Adressen, die erst durch Rechnen zum Zeiger werden (aus literals_left.txt durchgesehen)
SPECIAL = [
    (re.compile(r"(#define HW_MAIN_MEM\s+)(0x02000000)\b"), r"\1KH_DS(\2)"),
    (re.compile(r"(#define HW_LCDC_VRAM\s+)(0x06800000)\b"), r"\1KH_DS(\2)"),
    (re.compile(r"(?<!KH_DS\()\b(0x06[02]00000)(?=\s*(?:\)|\+ GetBG))"), r"KH_DS(\1)"),
    (re.compile(r"(\(void \*\)\(offset \+ (?:0x\w+ \+ )?)(0x[567][0-9a-fA-F]{6})\)"), r"\1KH_DS(\2))"),
]


def put(target: Path, text: str):
    target.parent.mkdir(parents=True, exist_ok=True)
    if not target.exists() or target.read_text(encoding="utf-8", errors="replace") != text:
        target.write_text(text, encoding="utf-8", newline="\n")


def finish():
    """Nacharbeit an build/gen; laeuft auch allein (--fix), ohne die lange Aufbereitung."""
    hooks = captured.get("hooks", prepare.HOOKS)
    shifted_headers()
    files = {line.split(": ")[0] for line in (OUT / "literals_left.txt").read_text(encoding="utf-8").splitlines() if line}
    changed = 0
    for rel in sorted(files):
        p = OUT / "src" / rel
        old = p.read_text(encoding="utf-8")
        text = old
        for pattern, by in SPECIAL:
            text = pattern.sub(by, text)
        while re.search(r"KH_DS\(\(?KH_DS\(|KH_DS\(\(0x", text):  # nie doppelt verschieben
            text = re.sub(r"KH_DS\(\((0x\w+)\)\)", r"KH_DS(\1)", text)
            text = re.sub(r"KH_DS\(\(KH_DS\((0x\w+)\)\)\)", r"KH_DS(\1)", text)
            text = re.sub(r"KH_DS\(KH_DS\((0x\w+)\)\)", r"KH_DS(\1)", text)
        if text != old:
            put(p, text)
            changed += 1
    # GCC lehnt eine extern-Zeile vor der eigenen static-Fassung derselben Datei ab
    for p in (OUT / "src" / "libs" / "nns").rglob("*.c"):
        old = text = p.read_text(encoding="utf-8")
        for name in set(re.findall(r"^\s*static\s+(?:inline\s+)?[\w \t\*]*?\b(\w+)\s*\(", text, re.M)):
            text = re.sub(rf"(?m)^extern\s[^;{{}}\n]*\b{name}\s*\([^;{{}}]*\)\s*;[^\n]*$", "", text)
        text = text.replace("*(*(AdpcmState **)&srcp)++", "*(*(AdpcmState **)&srcp)++")
        text = text.replace("*((AdpcmState *)srcp)++", "*(*(AdpcmState **)&srcp)++")
        if text != old:
            put(p, text)
            changed += 1
    # Der DS fuehrt den Filmdecoder als Maschinencode im ITCM aus; hier rechnet die C++-Fassung der Dekompilierung.
    movie = next((OUT / "src").rglob("Ov024_MobiClip_DecodeFrame.c"))
    text = movie.read_text(encoding="utf-8")
    call = "(*(int (**)(int))(ctx + 0x38))(*(int *)(ctx + 0x34));"
    if call in text:
        text = "extern int MobiClip_DecodeFrameCore(void *state);\n" + text
        put(movie, text.replace(call, "MobiClip_DecodeFrameCore((void *)*(int *)(ctx + 0x34));"))
        changed += 1
    # Kopfdateien neben der Originalquelle
    for p in (OUT / "src").rglob("dsprot_*.c"):
        origin = prepare.DECOMP / p.relative_to(OUT / "src").parent
        old = p.read_text(encoding="utf-8")
        text = re.sub(
            r'#include "(\w+\.h)"', lambda m: f'#include "{(origin / m[1]).as_posix()}"' if (origin / m[1]).exists() else m[0], old
        )
        if text != old:
            put(p, text)
            changed += 1
    for name in ("NNSi_G3dSendTexMtxMode0.c", "NNSi_G3dSendTexMtxMode2.c"):
        for p in (OUT / "src").rglob(name):
            old = p.read_text(encoding="utf-8")
            text = re.sub(r"(?<!KH_DS\()(0x01ffa[15][f9]8)", r"KH_DS(\1)", old)
            if text != old:
                put(p, text)
                changed += 1
    # Zwei Wartepunkte, die select_hooks zusammen mit PC-Zusaetzen verwirft (Filmschleifen ohne eigenes Warten)
    wait = "{ extern void khdays_wait_point(void); khdays_wait_point(); }\n"
    for name, before, after in (
        ("Ov012_RunOpeningScene.c", "                } while (Ov024_TickStreamSlots() == 0);\n", 1),
        (None, "            }\n        }\n\n    drain:\n", 0),
    ):
        targets = (OUT / "src").rglob(name) if name else (OUT / "src").rglob("Ov024_*.c")
        for p in targets:
            text = p.read_text(encoding="utf-8")
            if before in text and "khdays_wait_point" not in text:
                new = wait + before if after else before.replace("            }\n", "            }\n" + wait, 1)
                put(p, text.replace(before, new, 1))
                changed += 1
    # Der Einstieg eines Gegner-Overlays ist seine Ladeadresse: dort liegt DS-Code, gemeint ist die uebersetzte Funktion
    for p in (OUT / "src").rglob("Ov107_LoadEnemyOverlay.c"):
        text = p.read_text(encoding="utf-8")
        before = "        ((void (*)(void))info->field_4)();\n"
        if "khdays_function(" not in text:
            assert before in text, "Ov107_LoadEnemyOverlay hat sich geaendert"
            put(p, text.replace(before, "        { extern void (*khdays_function(unsigned int reference))(void); khdays_function((unsigned int)info->field_4)(); }\n", 1))
            changed += 1
    # Testeinstieg: Tag und Mission des ersten Spielfelds (source/test_entry.c)
    for p in (OUT / "src").rglob("Ov002_ConstructGameplayScene.c"):
        text = p.read_text(encoding="utf-8")
        before = "    src = param_1 ? (char *)param_1 : (char *)&data_0204c240;\n"
        assert before in text, "Ov002_ConstructGameplayScene hat sich geaendert"
        if "kh_field_record" not in text:
            put(p, text.replace(before, before + "    { extern void kh_field_record(void *record); kh_field_record(src); }\n", 1))
            changed += 1
    # Dritter Ladeweg des Spiels (gepackte Archive): woher die Daten stammen. In prepare.HOOKS haengt daran mehr.
    for p in (OUT / "src").rglob("Archive_LoadFile.c"):
        text = p.read_text(encoding="utf-8")
        before = "    gFileLoader[5] = 0;\n    FS_CloseFile(&file);\n    return buf;\n"
        if "khdays_origin_loaded" not in text:
            if text.count(before) != 1:
                raise SystemExit("Archive_LoadFile hat sich geaendert")
            put(p, text.replace(before, "    { extern void khdays_origin_loaded(unsigned top, unsigned bottom, const void *buffer, unsigned size, int compressed);\n"
                "      khdays_origin_loaded(file.top, file.bottom, buf, buf != 0 ? size : 0, compressed != 0); }\n" + before))
            changed += 1
    # Die Eingriffe fuer KH2-Figuren aus prepare.HOOKS, falls build/gen aelter ist als deren Auswahl in select_hooks
    for key, changes in hooks.items():
        for before, after in changes:
            if "khdays_models_" not in after:
                continue
            address = key.split("@")[1]
            targets = list((OUT / "src").rglob(MODEL_HOOKS[address] + ".c"))
            if len(targets) != 1:
                raise SystemExit(f"{key}: {MODEL_HOOKS[address]}.c gibt es {len(targets)}-mal")
            for p in targets:
                text = p.read_text(encoding="utf-8")
                if after in text:
                    continue
                if text.count(before) != 1:
                    raise SystemExit(f"{p}: Stelle fuer {key} nicht gefunden")
                put(p, text.replace(before, after))
                changed += 1
    # KH2-Kamera und stufenloses Laufen (source/camera.c, runtime/camera); die uebrigen PC-Eingriffe dort entfallen
    wanted = re.compile(r"\b(?:khdays_kh2_camera_(?:follow|held|lock|commit|frame)|khdays_controls_move_(?:heading|rate|anim))\b")
    names = {"Ov002_Camera_UpdateFollow", "Ov002_TickCamera", "Ov002_ReaimActor", "Ov002_TickCameraTransition",
             "Ov022_HeadingFromHeldDpad", "Ov022_SteerIdleByAim"}
    left = [(before, after) for changes in hooks.values() for before, after in changes if wanted.search(after)]
    for name in sorted(names):
        targets = list((OUT / "src").rglob(name + ".c"))
        if len(targets) != 1:
            raise SystemExit(f"{name}.c gibt es {len(targets)}-mal")
        text = new = targets[0].read_text(encoding="utf-8")
        for pair in list(left):
            if pair[1] in new:
                left.remove(pair)
            elif new.count(pair[0]) == 1:
                new = new.replace(*pair)
                left.remove(pair)
        if new != text:
            put(targets[0], new)
            changed += 1
    if left:
        raise SystemExit(f"Kamera-Eingriffe ohne Stelle: {[a for _, a in left]}")
    # strcmp, strcpy und strtol kommen aus der C-Bibliothek von devkitARM
    mk = OUT / "sources.mk"
    lines = [l for l in mk.read_text(encoding="utf-8").split("\n") if not re.search(r"/(strcmp|strcpy|strtol)\.c", l)]
    put(mk, "\n".join(lines))
    print("Kopfdateien umgerechnet;", changed, "Dateien mit gerechneten Adressen angepasst")


def main():
    if "--fix" in sys.argv:
        return finish()
    OUT.mkdir(parents=True, exist_ok=True)
    dropped = select_hooks()
    (OUT / "dropped_hooks.txt").write_text("\n".join(dropped) + "\n", encoding="utf-8")
    prepare.rewrite_game = rewrite_game
    prepare.overlay_dispatch = overlay_dispatch
    sys.argv = ["prepare.py", "--out", str(OUT / "stage1")]
    try:
        prepare.main()
        raise SystemExit("prepare.py lief an der Abzweigung vorbei")
    except Captured:
        pass

    report, listed = [], []
    for path, rel in captured["sources"]:
        text = Path(path).read_text(encoding="utf-8", errors="replace")
        new = translate_literals(text, rel, report)
        target = OUT / "src" / rel
        target.parent.mkdir(parents=True, exist_ok=True)
        # "..."-Includes neben der Originaldatei bleiben auffindbar
        origin = (prepare.DECOMP / rel).parent.as_posix()
        new = re.sub(r'(?m)^(\s*#\s*include\s*)"((?:\.\./|\./)[^"]+)"', lambda m: f'{m[1]}"{origin}/{m[2]}"', new)
        if not target.exists() or target.read_text(encoding="utf-8") != new:
            target.write_text(new, encoding="utf-8", newline="\n")
        listed.append(rel)
    (OUT / "literals_left.txt").write_text("\n".join(report) + "\n", encoding="utf-8")
    (OUT / "sources.mk").write_text("GAME := \\\n" + " \\\n".join(listed) + "\n", encoding="utf-8", newline="\n")

    defines = ["/* Erzeugt von tools/prepare3ds.py: die Daten des Spiels an ihrem verschobenen Platz. */"]
    for n, a in sorted(captured["absolute"].items()):
        defines.append(f"{n} = 0x{host_address(a):08x};")
    (OUT / "symbols.ld").write_text("\n".join(defines) + "\n", encoding="utf-8", newline="\n")

    asm = ["@ Erzeugt von tools/prepare3ds.py: Aufrufe an Adressen, die sich mehrere Overlays teilen.", ".arm", ".text"]
    slots = [".data", ".align 2"]
    table = [".section .rodata", ".align 2", ".global kh_ovcall_table", "kh_ovcall_table:"]
    for target, candidates in sorted(captured["thunks"].items()):
        n = f"khdays_ovcall_{target:08x}"
        asm += [f".global {n}", f".type {n}, %function", f"{n}:", f"  ldr ip, ={n}_slot", "  ldr ip, [ip]", "  bx ip"]
        slots += [f"{n}_slot: .word kh_ovcall_unloaded"]
        table += [f"  .word {n}_slot, {o}, {f}" for o, f in candidates]
    table += ["  .word 0, 0, 0"]
    (OUT / "ovcalls.s").write_text("\n".join(asm + [".ltorg"] + slots + table) + "\n", encoding="utf-8", newline="\n")
    print("Quellen:", len(listed), " Datensymbole:", len(captured["absolute"]), " Overlay-Weichen:", len(captured["thunks"]))
    print("entfallene PC-Eingriffe:", len(dropped), " Adressen zur Durchsicht:", len(report))

    finish()


if __name__ == "__main__":
    main()
