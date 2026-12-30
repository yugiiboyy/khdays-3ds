/* An Kanten festhalten und hochklettern. Days kann das selbst (Ov022_FindClimbTarget, Zustand 9), verlangt aber 15 Bilder in der
 * Luft und eine Kante hoechstens 2,25 ueber den Fuessen; mit den kuerzeren Spruengen nach KH2 kam es fast nie dazu.
 * Fuer Roxas zaehlt die Zeit nicht mehr, und die Kante darf ein Stueck hoeher liegen. Ziel und Haltung rechnet das Spiel. */
#include <3ds.h>
#include "kh3ds.h"

#define AT(type, a, at) (*(type *)((u8 *)(a) + (at)))
enum { AIM_Y = 0x490, METER = 0x65c, READY = 0xf000, HIGHER = 0xa00 };
int kh_climb = 1; /* optionen.txt: klettern */
extern int GetEntryField20ByIndex(int n);

extern int __real_Ov022_FindClimbTarget(void *actor);
#ifdef KH_LEDGE_TEST
/* Test: sucht rings um Roxas eine Kante und laesst ihn davor fallen */
void kh_ledge_test(void *a)
{
    extern void func_ov022_02088218(int player, unsigned *to);
    static int clock, tried, done;
    int *const at = &AT(int, a, 0x48c), old[3] = {at[0], at[1], at[2]}, floor = AT(int, a, 0x10c), meter = AT(int, a, METER);
    u16 *const angle = &AT(u16, AT(void *, a, 0x20), 0x80), was = *angle;
    extern unsigned short gPadPressed;
    if (gPadPressed & 4) clock = 1;
    if (!clock || done) return;
    AT(int, a, 0x10c) = 0;
    for (int n = 0; n < 96 && !done; ++n, ++tried) {
        const int ring = tried / 64 % 60 + 1, way = tried % 8, look = tried / 8 % 8, up = tried / 3840 % 6;
        static const s8 dx[8] = {0, 1, 1, 1, 0, -1, -1, -1}, dz[8] = {1, 1, 0, -1, -1, -1, 0, 1};
        at[0] = old[0] + dx[way] * ring * 0xa00, at[2] = old[2] + dz[way] * ring * 0xa00, at[1] = old[1] + (up + 1) * 0xc00;
        *angle = (u16)(look * 0x2000);
        AT(int, a, METER) = READY;
        if (__real_Ov022_FindClimbTarget(a)) {
            unsigned to[3] = {(unsigned)at[0], (unsigned)at[1] + 0x800, (unsigned)at[2]};
            kh_log("Kante gefunden nach %d Versuchen: %d %d %d, Blick %x", tried, at[0], at[1], at[2], *angle);
            done = 1;
            at[0] = old[0], at[1] = old[1], at[2] = old[2];
            AT(int, a, 0x10c) = floor;
            AT(int, a, METER) = meter;
            func_ov022_02088218(0, to);
            return;
        }
    }
    at[0] = old[0], at[1] = old[1], at[2] = old[2];
    *angle = was;
    AT(int, a, 0x10c) = floor;
    AT(int, a, METER) = meter;
    if (tried % 3840 < 96) kh_log("Kante: Suche %d, Roxas bei %d %d %d, Boden %d, Platz %d", tried, old[0], old[1], old[2], AT(int, a, 0x104), AT(short, a, 0x66));
    if (tried >= 23040 && tried < 23040 + 96) kh_log("Kante: keine in der Naehe");
}
#endif
int __wrap_Ov022_FindClimbTarget(void *a)
{
    extern int QueryActiveStateOrDelegate(void), Session_IsActive(void);
    const int here = (void *)GetEntryField20ByIndex(QueryActiveStateOrDelegate()) == a;
    int found, meter;
    if (!kh_climb || (!here && !Session_IsActive())) return __real_Ov022_FindClimbTarget(a);
    meter = AT(int, a, METER);
    AT(int, a, METER) = READY;
    found = __real_Ov022_FindClimbTarget(a);
    if (!found) {
        AT(int, a, AIM_Y) += HIGHER;
        found = __real_Ov022_FindClimbTarget(a);
        AT(int, a, AIM_Y) -= HIGHER;
    }
    if (found) {
        extern volatile unsigned kh_ledge_grabbed; /* sway.cpp: Figur und Kamera gleiten dorthin */
        if (here) ++kh_ledge_grabbed;
        kh_log("Kante: Roxas haelt sich fest, Hoehe %d", AT(int, a, AIM_Y));
    }
    else AT(int, a, METER) = meter;
    return found;
}
