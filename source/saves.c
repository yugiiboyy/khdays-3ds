/* Speichern im Schloss (Overlay 8 und 25), am Tagesende (9) und Laden im Titelbild (0) laufen ueber das Menue nach KH2.
 * Die Seiten des Spiels bleiben dahinter geladen, damit Oeffnen, Schliessen und Ueberblenden seine eigenen sind. */
#include <3ds.h>
#include "../build/port/runtime/core/window.h"
#include "hud.h"
#include "kh3ds.h"
#include "slots.h"

#define AT(type, a, at) (*(type *)((u8 *)(a) + (at)))
extern long long OS_GetTick(void);
extern void Ov008_SetTargetSlot(int entry, int target), Ov025_SetTargetSlot(int entry, int target), Ov009_StartScreenTransition(int a, int b);
extern char *data_ov000_0205ac24;
extern void Ov000_MarkSceneReady(int slot), Ov000_HandleLoadConfirm(void);

/* phase 0: der Platz wird gewaehlt. 1: das Menue lief, die Seite geht zu */
static int saved_here(void *page, int phase_at, int state_at, const char *where)
{
    int saved, r;
    if (AT(int, page, phase_at) != 0 || AT(int, page, state_at) != 0 ) return 0;
    r = kh_slots_menu(KH_SLOTS_SAVE, 0, &saved);
    if (r == KH_SLOTS_NONE) return 0;
    kh_log("Speichermenue (%s): %s", where, saved ? "gespeichert" : "nicht gespeichert");
    AT(int, page, phase_at) = 4; /* fertig: nichts mehr waehlen */
    return 1;
}

extern void __real_Ov008_SaveMenuTick(void *page);
void __wrap_Ov008_SaveMenuTick(void *page)
{
    if (saved_here(page, 4, 0x23c, "Schloss")) Ov008_SetTargetSlot(0, -1);
    __real_Ov008_SaveMenuTick(page);
}

extern void __real_Ov025_SaveMenuTick(void *page);
void __wrap_Ov025_SaveMenuTick(void *page)
{
    if (saved_here(page, 4, 0x23c, "Schloss, 2")) Ov025_SetTargetSlot(0, -1);
    __real_Ov025_SaveMenuTick(page);
}

extern void __real_Ov009_TickSaveCommitState(void *page);
void __wrap_Ov009_TickSaveCommitState(void *page)
{
    if (saved_here(page, 8, 0x240, "Tagesende")) Ov009_StartScreenTransition(-1, -1);
    __real_Ov009_TickSaveCommitState(page);
}

/* Nach der Wahl eines Spielstands blendet das Spiel seine eigene Liste aus und zeigt sie dabei noch einmal: der
 * Touchscreen bleibt dunkel, bis das Titelbild (Szene 1) verlassen ist. */
static int stay_dark;
extern void __real_SetMasterBrightnessSub(int v);
void __wrap_SetMasterBrightnessSub(int v)
{
    if (stay_dark && ((const volatile u32 *)KHDAYS_W(0x0204bda8u))[2] != 1) stay_dark = 0;
    __real_SetMasterBrightnessSub(stay_dark ? -16 : v);
}

/* Titelbild: statt den Touchscreen aufzublenden kommt unser Menue; danach geht es weiter wie nach der Wahl des Spiels */
static int title_menu(int dark)
{
    char *const c = data_ov000_0205ac24;
    static int told;
    extern int kh_picture_on;
    extern unsigned short gPadPressed;
    const int mission = AT(u8, c, 0x4acc) != 0;
    int saved, r = KH_SLOTS_NONE;
    if (!kh_picture_on) { /* Schnelldurchlauf im Test: noch ist nichts zu sehen */
        if (!(gPadPressed & 1)) return 1;
        r = AT(int, c, 0x4b08);
    } else if (AT(s16, c, 0x6a48) == 0) r = kh_slots_menu(mission ? KH_SLOTS_MISSION : KH_SLOTS_LOAD, AT(int, c, 0x4b08), &saved);
    if (r == KH_SLOTS_NONE) { /* es fehlt etwas */
        if (told++ % 64 == 0) kh_log("Lademenue: das Spiel zeigt sein eigenes (%d, %x)", AT(u8, c, 0x4acc), AT(int, c, 0x6a48));
        return 0;
    }
    kh_log("Lademenue: %d%s", r, dark ? "" : " (nachgeholt)");
    AT(int, c, 0x4d94) = 0;
    if (r >= 0) {
        AT(int, c, 0x4b08) = r;
        AT(u8, c, 0x4ace) = (u8)r;
        if (mission) { /* beide Fragen sind beantwortet: das Spiel laedt den Platz oder die Vorlage des Gastspiels selbst */
            const unsigned short pad = gPadPressed;
            AT(int, c, 0x4ad4) = 1;
            AT(int, c, 0x4b70) = 1;
            AT(u16, c, 0x4af8) = 0;
            gPadPressed = 1;
            Ov000_HandleLoadConfirm();
            gPadPressed = pad;
        } else {
            Ov000_MarkSceneReady(r);
        }
        stay_dark = 1;
        __real_SetMasterBrightnessSub(-16);
        AT(int, c, 0x4ad0) = 6;
    } else {
        AT(long long, c, 0x4ae4) = OS_GetTick() - (dark ? 0x4cb51 : 0);
        AT(int, c, 0x4ad8) = 7;
        AT(int, c, 0x4ad0) = 0;
    }
    return 1;
}

extern void __real_Ov000_TickFadeThenEnterState2(void);
void __wrap_Ov000_TickFadeThenEnterState2(void)
{
    if (!title_menu(1)) __real_Ov000_TickFadeThenEnterState2();
}

extern void __real_Ov000_HandleSaveSlotInput(void);
void __wrap_Ov000_HandleSaveSlotInput(void)
{
    if (!title_menu(0)) __real_Ov000_HandleSaveSlotInput();
}
