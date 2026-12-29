/* Die Zeit des DS aus dem Systemtakt: 268111856 Hz sind genau 8 x 33513982 Hz. */
#include <3ds.h>
#include "../build/port/runtime/core/clock.h"

static u64 start;
static LightEvent wake;
u64 kh_idle_ticks; /* Wartezeit des Hauptkerns, fuer die Messung */
int kh_fast; /* Vorspulen im Testbetrieb */

void khdays_clock_init(void)
{
    start = svcGetSystemTick();
    LightEvent_Init(&wake, RESET_ONESHOT);
}
/* Zeit, die fuer das Spiel nicht vergangen ist (langsames Zeichnen): Zeitlupe statt verpasster Bilder. */
void kh_clock_skip(u64 ticks) { start += ticks; }
u64 khdays_clock_cycles(void) { return (svcGetSystemTick() - start) / 8; }
double khdays_clock_rate(void) { return 1.0; }
void khdays_clock_lock_screen(int on) { (void)on; }
void khdays_clock_vblank(u64 vblank) { (void)vblank; }
void khdays_clock_hold(unsigned reason, int on) { (void)reason; (void)on; }
int khdays_clock_held(unsigned reason) { (void)reason; return 0; }
void khdays_clock_wake(void) { LightEvent_Signal(&wake); }

void khdays_clock_sleep_until_or_woken(u64 cycle)
{
    const u64 now = khdays_clock_cycles();
    extern u32 kh_test_step;
    if (cycle > now && (kh_test_step != 0 || kh_fast)) {
        start -= (cycle - now) * 8; /* Testbetrieb: Wartezeit ueberspringen */
    } else if (cycle > now) {
        const u64 began = svcGetSystemTick();
        LightEvent_WaitTimeout(&wake, (s64)((cycle - now) * 1000000000ull / KHDAYS_CLOCK_HZ));
        kh_idle_ticks += svcGetSystemTick() - began;
    }
}
void khdays_clock_sleep_until(u64 cycle)
{
    const u64 now = khdays_clock_cycles();
    if (cycle > now) {
        svcSleepThread((s64)((cycle - now) * 1000000000ull / KHDAYS_CLOCK_HZ));
    }
}
