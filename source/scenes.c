#include <string.h>
/* HD-Videos anstelle der Zwischenszenen (optionen.txt: hd_szenen). Beginnt im Skript einer Szene ihr ueberspringbares
 * Stueck, wird sie an der Pruefsumme ihres Skripts erkannt (tools/scene_table.py), ihr Video gespielt und dann das
 * Ueberspringen des Spiels ausgeloest. Vorgehen und Zuordnung nach runtime/movies aus khdays-port (MIT). */
#include <3ds.h>
#include <stdio.h>
#include <unistd.h>
#include "../build/port/runtime/core/window.h"
#include "kh3ds.h"

int kh_hd_scenes = 1;

extern int kh_video_play(const char *path); /* video.c */
extern int kh_video_last;                   /* der zuletzt als HD-Video gezeigte Film */
extern void SoundMgr_StopAllSePlayers(void);
extern void GameState_SetField(int field, int bits, int value);
extern int __real_Game_ActionSetBranchTarget(u8 *state, int *operand);

static const struct { u32 first, words, hash; int skip; const char *file; } scenes[] = {
#include "../build/scenes.inc"
};
static int watched;

int __wrap_Game_ActionSetBranchTarget(u8 *state, int *operand)
{
    enum { DEPTH = 0x124, ENTRIES = 4, ENTRY = 0x48, START = 0xc, SKIP = 0x588, SKIP_MARK = 0x2484 };
    const int end = *operand == -1, result = __real_Game_ActionSetBranchTarget(state, operand);
    const u32 *script;
    if (end) {
        if (watched) { /* sonst ueberspraenge sich auch die naechste Szene */
            GameState_SetField(SKIP_MARK, 1, 0);
            watched = 0;
        }
        return result;
    }
    if (!kh_hd_scenes || (*(const u8 *)KHDAYS_W(0x0204c240u) & 4) != 0) { /* nicht im Missionsmodus */
        return result;
    }
    script = *(const u32 **)(state + ENTRIES + *(u32 *)(state + DEPTH) * ENTRY + START) - 1;
    if (((u32)script & 3) != 0 || (u32)script < 0x0a000000u || (u32)script >= 0x0a400000u) {
        return result;
    }
    for (unsigned i = 0; i < sizeof(scenes) / sizeof(scenes[0]); ++i) {
        u32 hash = 0x811c9dc5u;
        int played = 0;
        if (scenes[i].first != *script || (u32)(script + scenes[i].words) > 0x0a400000u) {
            continue;
        }
        for (u32 n = 0; n < scenes[i].words; ++n) {
            hash = (hash ^ script[n]) * 0x01000193u;
        }
        if (hash != scenes[i].hash) {
            continue;
        }
        if (scenes[i].skip) {
            int movie = 0;
            sscanf(scenes[i].file, "%d", &movie);
            played = movie == kh_video_last; /* der Film davor hat sie schon gezeigt */
        } else {
            char path[64];
            snprintf(path, sizeof(path), "sdmc:/3ds/khdays/video/%s.khv", scenes[i].file);
            played = access(path, 0) == 0 && kh_video_play(path);
        }
        kh_log("Szene %s: %s", scenes[i].file, played ? "als HD-Video" : "wie auf dem DS");
        if (played) {
            SoundMgr_StopAllSePlayers();
            *(volatile u32 *)(state + SKIP) = 1;
            watched = 1;
        }
        break;
    }
    return result;
}

/* --- Ergebnis einer Mission ---------------------------------------------------------------------------
 * Days laedt hier fuer jedes der 630 Items das Symbol, auch wenn es schon da ist; es gibt nur gut 200 verschiedene. */
static unsigned char icon_there[256];

void __wrap_Ov005_LoadItemTextures(void)
{
    extern void __real_Ov005_LoadItemTextures(void);
    const u64 began = svcGetSystemTick();
    memset(icon_there, 0, sizeof(icon_there));
    __real_Ov005_LoadItemTextures();
    kh_log("Ergebnis: Symbole in %.0f ms geladen", (double)(svcGetSystemTick() - began) / CPU_TICKS_PER_MSEC);
}

void __wrap_Ov005_LoadTextureResource(void *entry, int id)
{
    extern void __real_Ov005_LoadTextureResource(void *entry, int id);
    if (id >= 0 && id < 256) {
        if (icon_there[id]) {
            return;
        }
        icon_there[id] = 1;
    }
    __real_Ov005_LoadTextureResource(entry, id);
}

/* Szenen, die das Spiel selbst zeichnet: START fragt wie in den HD-Szenen, ob uebersprungen werden soll. Moeglich ist es, sobald
 * das Skript sein Ziel dafuer kennt (+0x584); abgebrochen wird auf dem Weg des Pausenmenues. */
extern int kh_ask_skip(void), GetMasterBrightnessMain(void), PauseMenu_GetMode(void), Session_IsActive(void), LoadGlobalU16At0(void);
extern void SoundMgr_StopAllSePlayers(void), Ov023_RequestEventSkip(void);
extern unsigned short gPadPressed;
extern int data_ov023_0208a784[2];
extern int __real_PauseMenu_PollInput(void);
int __wrap_PauseMenu_PollInput(void)
{
    if ((gPadPressed & 8) && (LoadGlobalU16At0() & 4) && !Session_IsActive() && PauseMenu_GetMode() == 0 && GetMasterBrightnessMain() == 0) {
        char *const root = (char *)data_ov023_0208a784[1];
        if (root != NULL && *(int *)(root + 0x4b88 + 0x584) != 0 && *(int *)(root + 0x4b88 + 0x588) == 0) {
            if (kh_ask_skip()) {
                SoundMgr_StopAllSePlayers();
                Ov023_RequestEventSkip();
                GameState_SetField(0x2484, 1, 1);
            }
            return 0;
        }
    }
    return __real_PauseMenu_PollInput();
}
