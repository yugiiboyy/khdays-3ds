#!/bin/sh
# Linkt alles zu build/khdays.3dsx. Aufruf in port3ds: sh link.sh
set -e
B=C:/devkitPro/devkitARM/bin
export TMP="$(cygpath -m "$PWD")/build/tmp"; export TEMP="$TMP"
ICON=symbol/symbol.png # eigenes Bild, 48 x 48; liegt nicht im Repo
[ -f $ICON ] || ICON=build/symbol.png # aus der eigenen KH2-ISO: tools/banner_own.py
[ -f $ICON ] || ICON=art/icon.png
python - <<'PY'
from pathlib import Path
import re
game = re.findall(r"^(\S+\.c)\b", Path("build/gen/sources.mk").read_text(), re.M)
objs = [f"build/game/{g}.o" for g in game]
objs += [p.as_posix() for p in Path("build/rt").rglob("*.o")]
missing = [o for o in objs if not Path(o).exists()]
if missing:
    print(len(missing), "Objektdateien fehlen, z. B.", missing[:5])
Path("build/link.rsp").write_text("\n".join(o for o in objs if o not in set(missing)) + "\n")
PY
$B/arm-none-eabi-g++.exe -specs=3dsx.specs -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft -Wl,-Map,build/khdays.map \
  -Wl,--wrap=__system_allocateHeaps -Wl,--wrap=malloc -Wl,--wrap=free -Wl,--wrap=_free_r -Wl,--wrap=_realloc_r -Wl,--wrap=calloc -Wl,--wrap=realloc -Wl,--wrap=linearAlloc -Wl,--wrap=linearMemAlign -Wl,--wrap=linearFree -Wl,--wrap=gfxScreenSwapBuffers -Wl,--wrap=FS_OpenFile -Wl,--wrap=DrawGlyphLine -Wl,--wrap=ClearAreaLine -Wl,--wrap=Scene_RequestPending -Wl,--wrap=Ov002_CreateActorFromMarker -Wl,--wrap=Ov007_SceneInit -Wl,--wrap=Ov007_RequestSceneChange -Wl,--wrap=Ov005_LoadItemTextures -Wl,--wrap=Ov005_LoadTextureResource -Wl,--wrap=Ov022_UpdateCommandInput -Wl,--wrap=Ov002_ElementChoiceStep -Wl,--wrap=Ov002_AdvanceRosterSetup -Wl,--wrap=GameState_GetField -Wl,--wrap=SetMasterBrightnessSub -Wl,--wrap=Ov022_FindClimbTarget -Wl,--wrap=PauseMenu_PollInput -Wl,--wrap=Ov000_HandleSaveSlotInput -Wl,--wrap=Ov008_SaveMenuTick -Wl,--wrap=Ov025_SaveMenuTick -Wl,--wrap=Ov009_TickSaveCommitState -Wl,--wrap=Ov000_TickFadeThenEnterState2 -Wl,--wrap=Ov008_BuildMenuListFrom -Wl,--wrap=Ov022_ReadSelectionInput -Wl,--wrap=Ov002_Camera_UpdateFollow -Wl,--wrap=Ov002_TickLockedCamera -Wl,--wrap=Ov002_CreatePanelSession -Wl,--wrap=Ov002_SceneApplyPanelRequest -Wl,--wrap=Ov002_SceneClosePanelStep -Wl,--wrap=Ov025_DrawStatusField -Wl,--wrap=Slot_EvalPackedParam -Wl,--wrap=Ov022_StepComboState -Wl,--wrap=Ov022_PickComboPhase -Wl,--wrap=Ov022_TryBlockHit -Wl,--wrap=Ov022_TranslateCommandToAction -Wl,--wrap=Ov022_InitActor -Wl,--wrap=Ov022_EnterActorState -Wl,--wrap=NNS_G3dGlbFlush -Wl,--wrap=NNS_G3dGlbFlushP -Wl,--wrap=OS_WaitVBlankIntr -Wl,--wrap=Pad_Sample -Wl,--wrap=Ov024_MobiClip_OpenStreams -Wl,--wrap=Ov024_TickStreamSlots -Wl,--wrap=Ov000_FadeOutAndStartMovie -Wl,--wrap=Ov002_LoadObjectRecordsAndDrops -Wl,--wrap=func_020200b4 -Wl,--wrap=Game_ActionSetBranchTarget -Wl,--wrap=func_ov022_020b09e0 -Wl,--wrap=Ov022_ClampAngleTowardTarget -Wl,--wrap=Ov022_ComputeStrengthDamage \
  -Wl,--no-enum-size-warning -Wl,--no-warn-rwx-segments @build/link.rsp build/gen/symbols.ld -LC:/devkitPro/libctru/lib -lcitro3d -lctru -lm -o build/khdays.elf
python tools/fix_relocs.py build/khdays.elf
C:/devkitPro/tools/bin/smdhtool.exe --create "KH 358/2 Days" "Kingdom Hearts 358/2 Days" "unofficial port" $ICON build/khdays.smdh
python tools/smdh.py build/khdays.smdh
C:/devkitPro/tools/bin/3dsxtool.exe build/khdays.elf build/khdays.3dsx --smdh=build/khdays.smdh
ls -la build/khdays.3dsx
$B/arm-none-eabi-size.exe build/khdays.elf
