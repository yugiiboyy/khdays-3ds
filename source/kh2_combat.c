/* Kampf nach Art von Kingdom Hearts II (optionen.txt: kh2_kampf). Haengt sich per --wrap des Linkers (link.sh) an die
 * Kampffunktionen des Spiels (Overlay 22); die Zustaende selbst sind die des Spiels.
 *  - Block, Rolle und Lufterholung ab dem ersten Tag, die Rolle weicht Treffern aus
 *  - Tasten waehrend eines Schlags werden gemerkt und beim naechsten Zeitfenster ausgefuehrt
 *  - nach dem Treffer eines Schlags sofort in Block, Rolle oder Sprung abbrechen
 *  - eine Kombo hat einen Schlag mehr vor dem Schlussschlag, am Boden und in der Luft (optionen.txt: kombo_laenge)
 *  - Laufen mit 8 cm je 1/60 s mal roxas_tempo, Schlaege und Rolle laufen im selben Mass schneller ab,
 *    der Weg des Schlags bleibt gleich; am Boden wenden mit 30 Grad je Tick (KH2: 15 Grad je 1/60 s)
 *  - Reaktionskommandos (X): nach einem abgewehrten Treffer der Schlussschlag; Stellungsspiel (KH2: Daemmerlinge, hier
 *    alle Gegner, optionen.txt: stellungsspiel) im Bogen hinter den Gegner und Schlussschlag; bei Samurai der Duellschlag mit doppeltem Schaden */
#include <3ds.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "kh3ds.h"

typedef struct Actor Actor;
#define AT(type, a, at) (*(type *)((u8 *)(a) + (at)))
#define FLAGS(a) AT(u64, a, 0x0)
#define ID(a) AT(u8, a, 0x9)
#define PRESSED(a) AT(u16, a, 0x18)
#define ACTION(a) AT(u16, a, 0x1c)
#define ON_GROUND(a) (AT(u32, a, 0x24) & 4)
#define STATE(a) AT(void *, a, 0x460)
#define FLAGS2(a) AT(u64, a, 0x464)
#define FLAGS3(a) AT(u64, a, 0x46c)
#define FRAME(a) AT(int, a, 0x7b0)
#define COMBO(a) ((u8 *)(a) + 0x910)
#define PHASE(a) AT(int, a, 0xd8c)
#define AIM(a) AT(int, a, 0x2abc)
#undef BIT
#define BIT(n) (1ULL << (n))
enum { ATTACK = 1, JUMP = 2, DEFEND = 0x800 };
enum { EARLY = 0x5000 };
enum { S_LAUNCHED = 5, S_RECOVER = 0x1b, S_ROLL = 8, S_BLOCK = 0xb, S_COMBO = 0xe };
#ifdef KH2_TRACE
enum { KEEP = 10, REACT = 3000 };
#else
enum { KEEP = 10, REACT = 45 }; /* Kampfbilder (30 je Sekunde) */
#endif

extern int kh_kh2_combat;
extern int Session_IsActive(void);
extern int Ov022_IsFrameInComboWindow(void *combo, int frame);
extern int Ov022_LongestComboSlot(void *combo);
extern int Ov022_IsBit0Set(void *block);
extern int Ov022_ActorSetState(Actor *a, int state);
extern int Ov022_ResetTimersAndMaybeSignal(Actor *a, int signal);
extern void Ov022_ClampHitPoints(Actor *a);
extern int func_ov022_0209fc78(Actor *a, int part);
extern void func_ov022_0209c700(Actor *a);
extern void func_ov022_020b09c4(void *combo);
extern int __real_Slot_EvalPackedParam(int player, int kind);
extern int __real_Ov022_StepComboState(Actor *a);
extern void __real_Ov022_PickComboPhase(Actor *a);
extern int __real_Ov022_TryBlockHit(Actor *a, void *hit);
extern void __real_Ov022_TranslateCommandToAction(Actor *a);
extern void __real_Ov022_InitActor(Actor *a);

enum { K_DUSK = 0x42, K_SAMURAI = 0x43 };
enum { R_COUNTER, R_TURN, R_DUEL };
enum { OFFER = 45, PAUSE = 120, ARC = 11, CHASE = 12 };
int kh_reversal = 2;   /* Stellungsspiel: 0 aus, 1 nur Daemmerlinge wie in KH2, 2 alle Gegner */
int kh_soft_moves = 1; /* weiche Uebergaenge zwischen Roxas' Bewegungen (model_kh2_motions.cpp) */

int kh_combo_more = 1; /* Schlaege mehr je Kombo */
int kh_roxas_speed = 140; /* Tempo in Prozent: Laufen (100 = KH2, 8 cm je 1/60 s), Schlaege und Rolle (100 = Days) */
static int my_state;      /* Zustand der eigenen Figur */
extern void Ov022_SetAnimSpeed(Actor *a, int speed);
static int percent(void) { return kh_roxas_speed < 60 ? 60 : kh_roxas_speed; }
static int keep_attack, keep_defend, keep_jump, react, react_kind, react_pause, extra, boost;
static struct { int left, ticks; char *enemy; float from, radius; void *state; int chase; } arc;
static char *react_enemy;

static int leave_to(Actor *a, int state);
extern int kh_input_take_x(void);
static int mine(const Actor *a) { return kh_kh2_combat && ID(a) == 0 && !Session_IsActive(); }

int __wrap_Slot_EvalPackedParam(int player, int kind)
{
    /* Nummern: Parameter der Spieldatenbank 0x13; Werte sind die Mindeststufe, Ausruestung kann hoeher liegen */
    static const u8 least[0x34] = {
        [0x10] = 1, /* Rolle */
        [0x12] = 1, /* Rolle wehrt Treffer ab */
        [0x13] = 1, /* aus der Rolle angreifen */
        [0x15] = 1, /* Block */
        [0x17] = 1, /* aus dem Block angreifen */
        [0x1a] = 1, /* aus dem Block rollen */
        [0x27] = 2, /* zum Ziel gleiten, wenn der erste Schlag nicht reicht */
        [0x28] = 1, /* Lufterholung */
        [0x2e] = 1, /* ohne Stocken landen */
        [0x31] = 1, /* Kombo in den Sprung abbrechen */
        [0x32] = 1, /* Kombo in den Block abbrechen */
    };
    const int value = __real_Slot_EvalPackedParam(player, kind);
    if (kh_kh2_combat && player == 0 && kind > 0 && kind < 0x34 && value < least[kind] && !Session_IsActive()) {
        return least[kind];
    }
    return value;
}

void __wrap_Ov022_InitActor(Actor *a)
{
    if (ID(a) == 0) {
        keep_attack = keep_defend = keep_jump = react = react_pause = boost = 0;
        arc.left = arc.chase = 0;
    }
    __real_Ov022_InitActor(a);
}

/* Aus einem Zustand heraus, ohne Reste von Block oder Kombo */
static int leave_to(Actor *a, int state)
{
    int next;
    Ov022_ClampHitPoints(a);
    FLAGS(a) &= ~(BIT(22) | BIT(32));
    memset((u8 *)a + 0x8ec, 0, 12); /* vecAnchorDelta */
    next = state == JUMP ? Ov022_ResetTimersAndMaybeSignal(a, 0) : Ov022_ActorSetState(a, state);
    FLAGS3(a) &= ~BIT(4);
    FLAGS(a) |= BIT(29);
    func_ov022_0209c700(a);
    func_ov022_020b09c4(COMBO(a));
    PHASE(a) = 0;
    keep_attack = keep_defend = keep_jump = 0;
    return next;
}

/* --- Laengere Kombos ------------------------------------------------------------------------- */

/* Kombo: +0x468 Kette (+0x14 ihre Laenge), +0x470 laufender Schlag (+4 der naechste), +0x474 seine Nummer */
extern void __real_func_ov022_020b09e0(u32 *combo);
void __wrap_func_ov022_020b09e0(u32 *combo)
{
    Actor *a = (Actor *)((u8 *)combo - 0x910);
    const int n = (int)combo[0x11d];
    if (extra > 0 && mine(a) && n > 0 && combo[0x11c] != 0 && n + 1 >= *(int *)(combo[0x11a] + 0x14)
        && *(u32 *)(combo[0x11c] + 4) != 0) {
        /* der letzte Schlag der Kette ginge in den Schlussschlag ueber: noch einmal durch die Kette */
        --extra;
        combo[0x11d] = (u32)(n - 1);
        __real_func_ov022_020b09e0(combo);
        combo[0x11d] = (u32)n;
#ifdef KH2_TRACE
        kh_log("KH2: Schlag mehr");
#endif
        return;
    }
    __real_func_ov022_020b09e0(combo);
}

/* --- Laufen und Wenden ------------------------------------------------------------------------- */

int kh2_run_rate(int actor, int rate) { return mine((Actor *)actor) ? rate * 4 / 5 * percent() / 100 : rate; }
/* Laufbewegung im Takt der Schritte, sonst rutschen die Fuesse */
int kh2_run_anim(int actor, int scale) { return mine((Actor *)actor) ? scale * percent() / 100 : scale; }

/* Schlaege und Rolle: Bildfolge schneller; Trefferfenster und Weg haengen am Bild und gehen mit */
static void quicken(Actor *a)
{
    const int scale = 0x1000 * percent() / 100;
    if ((my_state == S_COMBO || my_state == S_COMBO + 1 || my_state == S_ROLL) && AT(int, a, 0x458) == 0x1000 && scale != 0x1000) {
        Ov022_SetAnimSpeed(a, scale);
    }
}

extern u32 __real_Ov022_ClampAngleTowardTarget(Actor *a, u32 angle);
u32 __wrap_Ov022_ClampAngleTowardTarget(Actor *a, u32 angle)
{
    int *limit = &AT(int, a, 0x4b0);
    const int days = *limit;
    u32 out;
    if (!mine(a) || !ON_GROUND(a) || days >= 0x1555) {
        return __real_Ov022_ClampAngleTowardTarget(a, angle);
    }
    *limit = 0x1555;
    out = __real_Ov022_ClampAngleTowardTarget(a, angle);
    *limit = days;
    return out;
}

/* --- Reaktionskommandos bei Gegnern ---------------------------------------------------------------- */

extern int __real_Ov022_ComputeStrengthDamage(Actor *a, int scale, int c, int d);
int __wrap_Ov022_ComputeStrengthDamage(Actor *a, int scale, int c, int d)
{
    const int damage = __real_Ov022_ComputeStrengthDamage(a, scale, c, d);
    if (boost > 0 && mine(a)) {
        const s64 more = (s64)damage * boost >> 12;
        return more > 0x3e7000 ? 0x3e7000 : (int)more;
    }
    return damage;
}

/* In der Liste stehen auch Roxas und die drei Partnerplaetze (Kennung 0xa1), Gegner haben 0x61 */
static int standing(const char *e) { return (AT(u16, e, 0) & 0xc0) == 0x40 && (AT(u16, e, 0x60) & 0x100) && AT(s16, e, 0x218) > 0 && AT(s16, e, 0x21a) > 0; }

static int any_enemy(Actor *a)
{
    extern char *Ov107_GetActorManager(void);
    extern int khdays_overlay_loaded(int id);
    const int *me = &AT(int, a, 0x48c);
    char *list, *node;
    int guard = 0;
    if (!khdays_overlay_loaded(107) || (list = Ov107_GetActorManager()) == NULL) {
        return 0;
    }
    list += 4;
    for (node = AT(char *, list, 4); node != NULL && node != list + 0x10 && guard < 64; node = AT(char *, node, 4), ++guard) {
        const char *e = AT(char **, node, 0xc) != NULL ? *AT(char **, node, 0xc) : NULL;
        if (e != NULL && standing(e) && abs(AT(int, e, 0xb0) - me[0]) < 0xc000 && abs(AT(int, e, 0xb8) - me[2]) < 0xc000) {
            return 1;
        }
    }
    return 0;
}

/* der naechste Gegner mit eigenem Kommando, NULL ohne; `only`: ob es ihn noch gibt */
static char *near_enemy(Actor *a, int *kind, const char *only)
{
    extern char *Ov107_GetActorManager(void);
    extern int khdays_overlay_loaded(int id);
    const int *me = &AT(int, a, 0x48c);
    char *best = NULL, *list, *node;
    float nearest = 3.0f;
    int guard = 0;
    if (!khdays_overlay_loaded(107) || (list = Ov107_GetActorManager()) == NULL) {
        return NULL;
    }
    list += 4;
    for (node = AT(char *, list, 4); node != NULL && node != list + 0x10 && guard < 64; node = AT(char *, node, 4), ++guard) {
        char *e = AT(char **, node, 0xc) != NULL ? *AT(char **, node, 0xc) : NULL;
        const int *at;
        float x, z, r;
        int k;
        if (e == NULL || !standing(e)) {
            continue;
        }
        if (only != NULL) {
            if (e == only) return e;
            continue;
        }
        k = AT(u8, e, 0x19c);
        if (k != K_SAMURAI && (kh_reversal == 0 || (k != K_DUSK && kh_reversal < 2))) {
            continue;
        }
        at = &AT(int, e, 0xb0);
        x = (float)(at[0] - me[0]) / 4096.0f;
        z = (float)(at[2] - me[2]) / 4096.0f;
        r = sqrtf(x * x + z * z);
        if (r < nearest && abs(at[1] - me[1]) < 0x1800) {
            nearest = r;
            best = e;
            *kind = k == K_SAMURAI ? R_DUEL : R_TURN;
        }
    }
    return best;
}

static int may_act(Actor *a)
{
    /* nicht bei Treffer (4, 13), Tod oder in Sperren (8, 17, 24, 45) */
    return ON_GROUND(a) && func_ov022_0209fc78(a, -1) && !(FLAGS(a) & (BIT(4) | BIT(8) | BIT(13) | BIT(17) | BIT(24) | BIT(45)));
}

static void face(Actor *a, float x, float z)
{
    AT(u16, AT(char *, a, 0x20), 0x80) = (u16)(int)(atan2f(x, z) * (32768.0f / 3.14159265f));
    AT(u16, AT(char *, a, 0x20), 4) |= 0x20;
}

static void free_hands(Actor *a)
{
    FLAGS2(a) &= ~(BIT(9) | BIT(32) | BIT(14));
    FLAGS3(a) &= ~BIT(32);
    memset((u8 *)a + 0x47c, 0, 12); /* vecDrift */
}

static void finisher(Actor *a, int power)
{
    free_hands(a);
    leave_to(a, 0);
    FLAGS(a) |= BIT(32); /* Kombo beginnt mit dem Schlussschlag */
    STATE(a) = (void *)Ov022_ActorSetState(a, S_COMBO);
    boost = power;
}

#ifdef KH2_TRACE
static void trace_arc(Actor *a, const char *when)
{
    extern char *Ov107_GetActorManager(void);
    const int *me = &AT(int, a, 0x48c), *go = &AT(int, a, 0x498);
    char *list = Ov107_GetActorManager() + 4;
    int guard = 0;
    kh_log("Bogen %s %d: ich %d %d %d, Schritt %d %d", when, arc.left, me[0] / 41, me[1] / 41, me[2] / 41, go[0] / 41, go[2] / 41);
    for (char *node = AT(char *, list, 4); node != NULL && node != list + 0x10 && guard < 64; node = AT(char *, node, 4), ++guard) {
        char *e = AT(char **, node, 0xc) != NULL ? *AT(char **, node, 0xc) : NULL;
        if (e != NULL) {
            const int *at = &AT(int, e, 0xb0);
            kh_log("   Gegner %p id %x/%x +40 %x +50 %x +60 %x tick %x hp %d Art %x: %d %d %d%s", e, AT(u16, e, 0), AT(u16, e, 2), AT(u32, e, 0x40), AT(u32, e, 0x50), AT(u32, e, 0x60), AT(u32, e, 0xc), AT(s16, e, 0x21a), AT(u8, e, 0x19c), at[0] / 41, at[1] / 41, at[2] / 41, e == arc.enemy ? " <- Ziel" : "");
        }
    }
}
#else
#define trace_arc(a, when) ((void)0)
#endif

/* Ein Schritt des Bogens: halb um den Gegner herum, dann der Schlussschlag in seinen Ruecken */
static void step_arc(Actor *a)
{
    const int *me = &AT(int, a, 0x48c), *at;
    float x, z, turn, part, radius;
    if (STATE(a) != arc.state || near_enemy(a, NULL, arc.enemy) == NULL) { /* getroffen, oder der Gegner ist weg */
        arc.left = 0;
        return;
    }
    trace_arc(a, "vorher");
    at = &AT(int, arc.enemy, 0xb0);
    --arc.left;
    part = (float)(arc.ticks - arc.left) / (float)arc.ticks;
    part = part * part * (3.0f - 2.0f * part); /* weich anlaufen und auslaufen, dabei an den Gegner heran */
    turn = arc.from + 3.14159265f * part;
    radius = arc.radius + (1.1f * 4096.0f - arc.radius) * part;
    x = (float)at[0] + sinf(turn) * radius;
    z = (float)at[2] + cosf(turn) * radius;
    AT(int, a, 0x498) += (int)(x - (float)me[0]);
    AT(int, a, 0x4a0) += (int)(z - (float)me[2]);
    face(a, (float)at[0] - x, (float)at[2] - z);
    if (arc.left == 0) {
        finisher(a, 0x1800);
        arc.state = STATE(a);
        arc.chase = CHASE;
    }
}

/* Weicht der Gegner beim Ausholen aus, bleibt Roxas an ihm dran */
static void step_chase(Actor *a)
{
    const int *me = &AT(int, a, 0x48c), *at;
    float x, z, r, step;
    if (STATE(a) != arc.state || near_enemy(a, NULL, arc.enemy) == NULL) {
        arc.chase = 0;
        return;
    }
    --arc.chase;
    if (arc.chase % 4 == 0) trace_arc(a, "danach");
    at = &AT(int, arc.enemy, 0xb0);
    x = (float)(at[0] - me[0]) / 4096.0f;
    z = (float)(at[2] - me[2]) / 4096.0f;
    r = sqrtf(x * x + z * z);
#ifdef KH2_TRACE
    kh_log("KH2: Stellungsspiel, Bild %x, Abstand %d cm", FRAME(a), (int)(r * 100));
#endif
    if (r < 0.1f) {
        return;
    }
    face(a, x, z);
    step = fminf(r - 1.1f, 0.4f);
    if (step > 0) {
        AT(int, a, 0x498) += (int)(x / r * step * 4096.0f);
        AT(int, a, 0x4a0) += (int)(z / r * step * 4096.0f);
    }
}

static void enemy_commands(Actor *a)
{
    const int *at, *me = &AT(int, a, 0x48c);
    float x, z;
    if (react_pause > 0) {
        --react_pause;
    }
    if (react > 0 && react_kind != R_COUNTER && near_enemy(a, NULL, react_enemy) == NULL) {
        react = 0;
    }
    if (react == 0 && react_pause == 0 && arc.left == 0 && may_act(a)) {
        react_enemy = near_enemy(a, &react_kind, NULL);
        if (react_enemy != NULL) {
            react = OFFER;
            react_pause = PAUSE + OFFER;
        } else {
            react_pause = 5;
        }
    }
    if (react == 0 || react_kind == R_COUNTER) {
        return;
    }
    if (kh_input_take_x() && may_act(a)) {
        react = 0;
        at = &AT(int, react_enemy, 0xb0);
        x = (float)(at[0] - me[0]);
        z = (float)(at[2] - me[2]);
        kh_log("KH2: Reaktionskommando %s", react_kind == R_TURN ? "Stellungsspiel" : "Duell");
        if (react_kind == R_DUEL) {
            face(a, x, z);
            finisher(a, 0x2000);
        } else {
            free_hands(a);
            arc.radius = fmaxf(sqrtf(x * x + z * z), 1.1f * 4096.0f);
            arc.from = atan2f(-x, -z);
            arc.ticks = arc.left = ARC;
            arc.enemy = react_enemy;
            face(a, x, z);
            STATE(a) = (void *)leave_to(a, S_ROLL); /* die Rolle wehrt Treffer ab */
            arc.state = STATE(a);
        }
    }
}

int __wrap_Ov022_StepComboState(Actor *a)
{
    if (mine(a) && ON_GROUND(a) && AT(void *, a, 0xd80) != NULL && !(FLAGS(a) & BIT(36))
        && FRAME(a) > Ov022_LongestComboSlot(COMBO(a))) {
        int next = 0;
        if (keep_defend > 0 && AIM(a) != -1 && Ov022_IsBit0Set((u8 *)a + 0x118c)) {
            next = leave_to(a, S_ROLL);
        } else if (keep_defend > 0 && AIM(a) == -1 && Ov022_IsBit0Set((u8 *)a + 0x1070)) {
            next = leave_to(a, S_BLOCK);
        } else if (keep_jump > 0) {
            next = leave_to(a, JUMP);
        }
        if (next != 0) {
            return next;
        }
    }
    return __real_Ov022_StepComboState(a);
}

void __wrap_Ov022_PickComboPhase(Actor *a)
{
    if (mine(a) && PHASE(a) == 0 && keep_attack > 0 && ACTION(a) == 0
        && Ov022_IsFrameInComboWindow(COMBO(a), FRAME(a))) {
        ACTION(a) = ATTACK;
        __real_Ov022_PickComboPhase(a);
        ACTION(a) = 0;
        if (PHASE(a) != 0) {
            keep_attack = 0;
        }
        return;
    }
    __real_Ov022_PickComboPhase(a);
}

int __wrap_Ov022_TryBlockHit(Actor *a, void *hit)
{
    const int blocked = __real_Ov022_TryBlockHit(a, hit);
#ifdef KH2_TRACE
    kh_log("KH2: Treffer auf %d, Flaggen %lx, abgewehrt %d, Zustand %p", ID(a), (unsigned long)AT(u32, hit, 0), blocked, STATE(a));
#endif
    if (blocked && mine(a)) {
        react = REACT;
        react_kind = R_COUNTER;
        kh_log("KH2: Treffer abgewehrt");
    }
    return blocked;
}

void __wrap_Ov022_TranslateCommandToAction(Actor *a)
{
    __real_Ov022_TranslateCommandToAction(a);
    if (!mine(a)) {
        return;
    }
#ifdef KH2_JUMP
    {
        extern int func_ov022_020881f8(int player);
        const int *p = (const int *)func_ov022_020881f8(0);
        if (!ON_GROUND(a)) kh_log("Sprung: Hoehe %d cm, Bild %d, Tempo %x", p[1] * 100 / 4096, FRAME(a), AT(int, a, 0x69c));
    }
#endif
#ifdef KH2_TRACE
    {
        static void *last;
        if (STATE(a) != last) {
            last = STATE(a);
            kh_log("KH2: Zustand %p, Bild %x, Tasten %x, Boden %d", last, FRAME(a), PRESSED(a), ON_GROUND(a) != 0);
        }
    }
#endif
    quicken(a);
    keep_attack = ACTION(a) == ATTACK ? KEEP : keep_attack - (keep_attack > 0);
    keep_defend = (PRESSED(a) & DEFEND) ? KEEP : keep_defend - (keep_defend > 0);
    keep_jump = (PRESSED(a) & JUMP) ? KEEP : keep_jump - (keep_jump > 0);
#ifdef KH2_TRACE
    {
        static int clock;
        if (++clock % 40 == 1) trace_arc(a, "Liste");
    }
#endif
#ifdef KH2_LAUNCH
    { /* Test: Roxas regelmaessig wegschleudern, dann einmal Y */
        static int clock;
        extern int Ov022_ActorSetState(Actor *a, int state);
        if (++clock >= 36 && ON_GROUND(a) && may_act(a)) {
            ((void (*)(Actor *, int))AT(void *, a, 0x664))(a, 8);
            STATE(a) = (void *)Ov022_ActorSetState(a, 5);
            AT(int, a, 0x58) = 0x500;
            AT(int, a, 0x484) = 0x300;
            clock = 0;
        }
        if (my_state == S_LAUNCHED || my_state == S_RECOVER) kh_log("Flug: Zustand %x, Bild %x, ab %x, Tempo %d", my_state, AT(int, a, 0x4cc), AT(int, a, 0x1c8c + 0x114), AT(int, a, 0x58));
        if (clock == 4) keep_defend = KEEP;
    }
#endif
    /* Stehaufmaennchen: weggeschleudert faengt sich Roxas in der Luft, wie in KH2 mit der Blocktaste (B wie in Days geht auch) */
    if (my_state == S_LAUNCHED && AT(int, a, 0x1c8c + 0x114) > EARLY) {
        AT(int, a, 0x1c8c + 0x114) = EARLY; /* Days erlaubt es auf Stufe 1 erst nach 12 Bildern, da liegt er schon */
    }
    if (my_state == S_LAUNCHED && !ON_GROUND(a) && (keep_defend > 0 || keep_jump > 0)) {
        PRESSED(a) |= JUMP;
    }
    if (arc.left > 0) {
        step_arc(a);
        return;
    }
    if (arc.chase > 0) {
        step_chase(a);
    }
    if (react > 0) {
        --react;
        if (react_kind == R_COUNTER && kh_input_take_x() && may_act(a)) {
            react = 0;
            finisher(a, 0x1000);
            kh_log("KH2: Reaktionskommando");
        }
    }
    enemy_commands(a);
}

/* Fuer Bild und Tasten: laeuft gerade ein Angebot? */
int kh2_prompt_kind(void) { return react > 0 ? react_kind : -1; }

/* Gegner in der Naehe: das Kommandomenue wird rot */
int kh2_battle(void)
{
    extern int GetEntryField20ByIndex(int n);
    static int hold;
    Actor *a = (Actor *)GetEntryField20ByIndex(0);
    if (a != NULL && any_enemy(a)) {
        hold = 90;
    } else if (hold > 0) {
        --hold;
    }
    return hold > 0;
}

/* HP, unter denen die Limit-Attacke bereit ist */
int kh2_limit(void)
{
    extern int GetEntryField20ByIndex(int n), Ov022_ComputeChipGauge(int block);
    const int a = GetEntryField20ByIndex(0);
    return a != 0 && *(int *)(a + 0x22f8 + 0x328) != 0 ? Ov022_ComputeChipGauge(a + 0x22f8) : 0;
}

/* Der Zustand der Figur fuer ihr KH2-Modell: Treffer in der Luft, Landung (runtime/mods/models.cpp) */
extern void khdays_models_actor_state(int actor, int state);
extern int __real_Ov022_EnterActorState(void *actor, int state, u32 timer);
int __wrap_Ov022_EnterActorState(void *actor, int state, u32 timer)
{
    khdays_models_actor_state((int)actor, state);
    if (ID(actor) == 0) {
        my_state = state;
        boost = 0;
        if (state == S_COMBO || state == S_COMBO + 1) {
            extra = kh_combo_more;
        }
    }
    return __real_Ov022_EnterActorState(actor, state, timer);
}

/* Kommandomenue mit dem Steuerkreuz wie in KH2: hoch und runter waehlen, links geht zurueck, rechts blaettert.
 * Dieselben Bedingungen wie beim Original (dort X halten und Steuerkreuz). */
extern void __real_Ov022_UpdateCommandInput(Actor *a);
extern u32 kh_input_take_cross(void);
extern int func_ov022_020ab350(Actor *a), Ov022_IsInputAllowedForActiveSlot(void), Ov002_Hud_IsPanelOpen(void);
extern int Ov002_RunShutdownHook(void), PauseMenu_GetMode(void);
extern void Ov002_PanelCursorNext(void), Ov002_PanelCursorPrev(void), Ov002_PanelCursorStepLeft(void), Ov002_PanelCursorStepRight(void);
extern u8 *data_ov002_0207f620;

void __wrap_Ov022_UpdateCommandInput(Actor *a)
{
    const u64 blocked = 1ULL << 10 | 1ULL << 45 | 1ULL << 13 | 1ULL << 11;
    const int menu = AT(u8, a, 0x2ab8);
    extern void kh_test_magic(void *actor);
    kh_test_magic(a);
    __real_Ov022_UpdateCommandInput(a);
    if (mine(a) && AT(u16, a, 0x12) != 0 && !(FLAGS(a) & blocked) && !(FLAGS2(a) & (1ULL << 29 | 1ULL << 38)) && menu != 2 && menu != 3
        && data_ov002_0207f620 != NULL && PauseMenu_GetMode() != 2 && !func_ov022_020ab350(a)
        && !Ov022_IsInputAllowedForActiveSlot() && !Ov002_RunShutdownHook() && !Ov002_Hud_IsPanelOpen()) {
        const u32 k = kh_input_take_cross();
        if (k & KEY_DDOWN) Ov002_PanelCursorNext();
        else if (k & KEY_DUP) Ov002_PanelCursorPrev();
        else if ((k & KEY_DLEFT) && data_ov002_0207f620[1] != 0) Ov002_PanelCursorStepLeft();
        else if ((k & KEY_DRIGHT) && data_ov002_0207f620[1] != 0) Ov002_PanelCursorStepRight();
    }
}
