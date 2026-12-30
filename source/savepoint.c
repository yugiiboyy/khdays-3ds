/* Die Portale am Boden (Rueckkehr zur Organisation) heilen Roxas und bieten das Speichern an (optionen.txt: speicherpunkt),
 * und Roxas fuehrt auf Wunsch von Anfang an zwei Schluesselschwerter (optionen.txt: zwei_schwerter).
 * Gespeichert wird wie im Menue des Spiels, aber in eine Kopie: das laufende Spiel bleibt unberuehrt. Die Merker der
 * laufenden Mission stehen darin wie vor ihr, das Laden beginnt deshalb wie sonst im Schloss. */
#include <3ds.h>
#include <stdlib.h>
#include <string.h>
#include "hud.h"
#include "kh3ds.h"
#include "slots.h"

#define AT(type, a, at) (*(type *)((u8 *)(a) + (at)))
enum { STATE_BYTES = 0x1cac, COPY = 0x2018, START = 0x20, SLOTS = 3, TEMP_FROM = 0x2080, TEMP_TO = 0x28e4, ROXAS = 0, ROXAS_DUAL = 0x13 };

int kh_save_points = 1, kh_two_blades = 0;

extern char *data_0204be14, *gGameState;
extern long long data_0204be1c;
extern u8 data_0204c240, data_0204be04, gPartyMembers[];
extern long long OS_GetTick(void);
extern unsigned long long func_02020368(unsigned long long a, unsigned long long b);
extern void MATH_CalcSHA1(void *digest, const void *data, int len);
extern int GameState_GetField(unsigned f, unsigned bits), GameState_IsFlagSet(int f);
extern void GameState_SetField(unsigned f, unsigned bits, unsigned v), GameState_SetFlag(int f), GameState_ClearFlag(int f);
extern int Rand16NextScaled(unsigned range), Session_IsActive(void), GetEntryField20ByIndex(int n), PauseMenu_GetMode(void);
extern void Ov022_ActorSetHp(u32 *a, int hp), PlaySound(int bank, int id), Slot_EvalPackedParamWith(int a, int b, int c);
extern int kh_backup_write(u32 to, const void *from, u32 size), khdays_backup_commit(void);
extern u8 *khdays_slots_byte(u32 offset, int writing, u32 *at);
extern int kh_input_take_x(void), kh2_battle(void);
extern void OS_ResetSystem(u32 parameter);

static u8 before[STATE_BYTES]; /* Spielstand beim Betreten des Feldes */
static int have_before;

/* --- Speichern --- */

static u32 field_of(const u8 *state, unsigned at, unsigned bits)
{
    char *const live = gGameState;
    u32 v;
    gGameState = (char *)state;
    v = (u32)GameState_GetField(at, bits);
    gGameState = live;
    return v;
}

/* 0 leer, 1 Spielstand, 2 beschaedigt; `state` zeigt dann auf eine Abschrift */
static int slot_state(int slot, u8 *copy)
{
    for (int n = 0; n < 2; ++n) {
        u8 digest[20];
        int zero = 1;
        for (u32 i = 0; i < COPY; ++i) {
            u32 at;
            const u8 *b = khdays_slots_byte(START + (u32)(slot * 2 + n) * COPY + i, 0, &at);
            if (b == NULL) return 2;
            copy[i] = *b;
        }
        for (int i = 0; i < 32; ++i) zero &= copy[i] == 0 || copy[i] == 0xff;
        if (zero && n == 0) return 0;
        MATH_CalcSHA1(digest, copy + 0x18, STATE_BYTES);
        if (AT(u32, copy, 0) == 0xc8f592a6u && memcmp(digest, copy + 4, 20) == 0) return 1;
    }
    return 2;
}

/* Der Platz dieses Durchgangs: der zuletzt von ihm beschriebene, sonst der erste leere; fremde Spielstaende bleiben. */
static int choose_slot(u8 *copy, u32 *highest)
{
    const u32 mine = (u32)GameState_GetField(0xc77, 16) << 16 | (u32)GameState_GetField(0xc87, 16);
    const int last = GameState_GetField(0xc98, 2);
    int own = -1, empty = -1;
    *highest = 0;
    for (int s = 0; s < SLOTS; ++s) {
        const int k = slot_state(s, copy);
        if (k == 0 && empty < 0) empty = s;
        if (k == 1) {
            const u32 n = field_of(copy + 0x18, 0xc77, 16) << 16 | field_of(copy + 0x18, 0xc87, 16);
            if (n > *highest) *highest = n;
            if (s == last && n == mine && mine != 0) own = s;
        }
    }
    return own >= 0 ? own : empty;
}

KhSaveSlot kh_save_slots[4];

/* Angaben fuer das Speichermenue; Antwort: der Platz dieses Durchgangs, sonst der erste leere, sonst der erste */
int kh_save_read(void)
{
    u8 *const copy = malloc(COPY);
    u32 count;
    int own;
    memset(kh_save_slots, 0, sizeof(kh_save_slots));
    kh_save_slots[3] = (KhSaveSlot){1, GameState_GetField(0, 9), AT(int, gGameState, 8),
        AT(int, gGameState, 0) + (int)func_02020368((unsigned long long)(OS_GetTick() - data_0204be1c) << 6, 0x1ff6210)};
    if (copy == NULL) return 0;
    for (int s = 0; s < SLOTS; ++s) {
        KhSaveSlot *const v = &kh_save_slots[s];
        v->state = slot_state(s, copy);
        if (v->state != 1) continue;
        v->day = (int)field_of(copy + 0x18, 0, 9);
        v->munny = AT(int, copy, 0x18 + 8);
        v->seconds = AT(int, copy, 0x18);
    }
    own = choose_slot(copy, &count);
    free(copy);
    return own >= 0 ? own : 0;
}

/* beide Abschriften leer, wie ein nie beschriebener Platz */
int kh_save_delete(int slot)
{
    u8 *const copy = calloc(1, COPY);
    int ok;
    if (copy == NULL) return 0;
    ok = kh_backup_write(START + (u32)slot * 2 * COPY, copy, COPY) && kh_backup_write(START + ((u32)slot * 2 + 1) * COPY, copy, COPY)
        && khdays_backup_commit();
    free(copy);
    kh_log("Speicherpunkt: Platz %d %s", slot + 1, ok ? "geloescht" : "nicht geloescht: FEHLER");
    return ok;
}

/* 1 gespeichert, 0 fehlgeschlagen */
int kh_save_to(int slot, int inside) /* inside: mitten in einem Auftrag */
{
    u8 *const copy = malloc(COPY);
    char *const live = gGameState;
    const long long elapsed = OS_GetTick() - data_0204be1c;
    u32 count;
    int ok;
    if (copy == NULL) return 0;
    choose_slot(copy, &count);
    ++count;
    memcpy(copy, data_0204be14, COPY);
    memcpy(copy + 0x18, live, STATE_BYTES);
    gGameState = (char *)copy + 0x18;
    *(int *)gGameState += (int)func_02020368((unsigned long long)elapsed << 6, 0x1ff6210);
    if (have_before && inside) {
        for (unsigned f = TEMP_FROM; f < TEMP_TO; ++f) GameState_SetField(f, 1, field_of(before, f, 1));
    }
    GameState_SetField(0x452, 9, (unsigned)GameState_GetField(0, 9));
    GameState_SetField(0xc4b, 2, (unsigned)Rand16NextScaled(GameState_GetField(0, 9) >= 26 ? 3 : 2));
    GameState_SetField(0xc98, 2, (unsigned)slot);
    GameState_SetField(0xc77, 16, count >> 16);
    GameState_SetField(0xc87, 16, count & 0xffff);
    GameState_ClearFlag(0x18bd);
    GameState_ClearFlag(0x18c9);
    gGameState = live;
    MATH_CalcSHA1(copy + 4, copy + 0x18, STATE_BYTES);
    AT(u32, copy, 0) = 0xc8f592a6u;
    ok = kh_backup_write(START + (u32)slot * 2 * COPY, copy, COPY) && kh_backup_write(START + ((u32)slot * 2 + 1) * COPY, copy, COPY)
        && khdays_backup_commit();
    if (ok) { /* daran erkennt das naechste Speichern den Platz wieder */
        GameState_SetField(0xc98, 2, (unsigned)slot);
        GameState_SetField(0xc77, 16, count >> 16);
        GameState_SetField(0xc87, 16, count & 0xffff);
    }
    free(copy);
    kh_log("Speicherpunkt: Platz %d, Zaehler %lu, %s", slot + 1, count, ok ? "gespeichert" : "FEHLER");
    return ok;
}

/* --- Portal --- */

static int offering;
static u32 offered; /* kh_hud_tick beim letzten Angebot */
int kh_save_offered(void) { return offering && kh_hud_tick - offered < 8; }

extern int __real_Ov002_ElementChoiceStep(char *e);
int __wrap_Ov002_ElementChoiceStep(char *e)
{
    static char *at;       /* das Portal, auf dem Roxas steht */
    static int part;
    const int result = __real_Ov002_ElementChoiceStep(e);
    char *const a = (char *)GetEntryField20ByIndex(0);
    const int *me, *it;
    float x, z, r;
    if (!kh_save_points || a == NULL || Session_IsActive() || (data_0204c240 & 4) || data_0204be04 != 0) return result;
    me = &AT(int, a, 0x48c);
    it = &AT(int, e, 0x1c);
#ifdef KH_PORTAL_TEST
    { /* Test: nach vier Sekunden halb verletzt, nach acht auf dem Portal */
        static int clock;
        if (++clock % 6 == 1) kh_log("Portal bei %d %d %d, Raum %d, Roxas %d %d %d, Raum %d", it[0], it[1], it[2], AT(u8, e, 0x10), me[0], me[1], me[2], AT(s16, a, 0x66));
        extern void func_ov022_02088218(int player, unsigned *to);
        if (clock == 90) func_ov022_02088218(0, (unsigned *)it);
        if (clock == 60) {
            Ov022_ActorSetHp((u32 *)a, AT(u16, a, 0x16) / 2);
        }
    }
#endif
    x = (float)(me[0] - it[0]) / 4096.0f;
    z = (float)(me[2] - it[2]) / 4096.0f;
    r = x * x + z * z;
    /* jeder Raum zaehlt seine Koordinaten von vorn: ein Portal nebenan an derselben Stelle gilt nicht */
    extern int Ov002_GetSlotTableByte(int slot);
    const int here = AT(s16, a, 0x66) >= 0 && AT(u8, e, 0x10) == Ov002_GetSlotTableByte(AT(s16, a, 0x66)); /* wie Ov002_ElementActorInRange */
    if (!here && at == e) offering = 0, at = NULL;
    if (!here) return result;
    if (r > 1.0f && at == e) offering = 0; /* daneben: das Kommando geht sofort weg */
    if (r > 1.0f || abs(me[1] - it[1]) > 0x1000 || AT(u16, a, 0x12) == 0) {
        if (at == e && r > 1.3f * 1.3f) {
            at = NULL;
        }
        return result;
    }
    if (at != e) {
        at = e;
        part = 0;
        kh_log("Speicherpunkt: Roxas steht darauf, HP %u von %u, Raum %d bei %d %d %d", AT(u16, a, 0x12), AT(u16, a, 0x16), AT(s16, a, 0x66), it[0], it[1], it[2]);
    }
    if (AT(u16, a, 0x12) < AT(u16, a, 0x16)) { /* voll in gut einer Sekunde */
        extern u32 kh_heal_since; /* hud.c: das Licht dazu */
        if (kh_heal_since == 0 || kh_hud_tick - kh_heal_since > 66) kh_heal_since = kh_hud_tick | 1u;
        part += AT(u16, a, 0x16);
        Ov022_ActorSetHp((u32 *)a, AT(u16, a, 0x12) + part / 36);
        part %= 36;
        if (AT(u16, a, 0x12) >= AT(u16, a, 0x16)) kh_log("Speicherpunkt: geheilt");
    }
    if (AT(u8, e, 0x1b6) == 0 && PauseMenu_GetMode() == 0 && !kh2_battle()) { /* gruenes Kommando, X oeffnet das Speichermenue */
        const int again = kh_save_offered();
        int saved;
#ifdef KH_PORTAL_TEST
        if (!again) kh_log("Angebot: %p bei %d %d %d, Roxas %d %d %d", e, it[0], it[1], it[2], me[0], me[1], me[2]);
#endif
        offered = kh_hud_tick;
        offering = 1;
        if (again && kh_input_take_x()) {
            const int title = kh_slots_menu(KH_SLOTS_PORTAL, 0, &saved) == KH_SLOTS_TITLE;
            kh_log("Speichermenue: %s%s", saved ? "gespeichert" : "nicht gespeichert", title ? ", zum Titelbildschirm" : "");
            if (title) {
                offering = 0;
                OS_ResetSystem((u32)-2);
            }
        }
    }
    return result;
}

/* --- Feld beginnt --- */

static int castle_now;
int kh_in_castle(void) { return castle_now; }

extern int __real_Ov002_AdvanceRosterSetup(int mode);
int __wrap_Ov002_AdvanceRosterSetup(int mode)
{
    extern char *data_ov002_0207fa00;
    char *const root = data_ov002_0207fa00;
    castle_now = AT(s16, root, 0x8ba8) >= 10000;
    if (AT(int, root, 0x8bcc) == -1 && !(data_0204c240 & 4) && !Session_IsActive()) {
        memcpy(before, gGameState, STATE_BYTES);
        have_before = 1;
        /* wie der Befehl 7 der Missionen: aus Roxas wird der mit zwei Schluesselschwertern. 108 und 1005 geben ihm selbst etwas */
        static int changed, icon;
        const int castle = castle_now; /* dort bliebe das Spiel mit dieser Figur stehen */
#ifdef KH_CASTLE_TEST /* als kaeme er gerade aus einer Mission */
        if (castle && gPartyMembers[3] == ROXAS) {
            changed = 1, icon = gPartyMembers[4];
            gPartyMembers[3] = ROXAS_DUAL, gPartyMembers[4] = 1;
            Slot_EvalPackedParamWith(0, 0x65, 1);
        }
#endif
        if (changed && (castle || !kh_two_blades)) {
            if (gPartyMembers[3] == ROXAS_DUAL) { /* nach dem Ergebnis hat das Spiel ihn schon selbst zurueckgesetzt */
                gPartyMembers[3] = ROXAS;
                gPartyMembers[4] = (u8)icon;
            }
            Slot_EvalPackedParamWith(0, 0x65, 0);
            changed = 0;
            kh_log("Roxas: wieder mit einem Schluesselschwert (Mission %d)", AT(s16, root, 0x8ba8));
        }
        if (kh_two_blades && !castle && mode != 6 && mode != 7 && gPartyMembers[3] == ROXAS && AT(s16, root, 0x8ba8) != 0x6c && AT(s16, root, 0x8ba8) != 0x3ed) {
            icon = gPartyMembers[4];
            changed = 1;
            gPartyMembers[3] = ROXAS_DUAL;
            gPartyMembers[4] = 1;
            Slot_EvalPackedParamWith(0, 0x65, 1);
            kh_log("Roxas: zwei Schluesselschwerter (Mission %d)", AT(s16, root, 0x8ba8));
        }
    }
    return __real_Ov002_AdvanceRosterSetup(mode);
}

/* Missionsmodus: dort entscheidet ein Merker, den die Tafeln setzen */
extern void __real_Ov008_BuildMenuListFrom(void *list);
void __wrap_Ov008_BuildMenuListFrom(void *list)
{
    __real_Ov008_BuildMenuListFrom(list);
    if (kh_two_blades) GameState_SetFlag(0x2010);
}
