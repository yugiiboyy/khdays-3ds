/* VBlank, Alarm und Warten des Spiels, nach runtime/core/events.c aus khdays-port (MIT). */
#include "../build/port/runtime/core/events.h"
#include "../build/port/gfx/g3d.h"
#include "../build/port/runtime/core/arm7.h"
#include "../build/port/runtime/core/clock.h"
#include "../build/port/runtime/core/io.h"
#include "../build/port/runtime/core/runtime.h"
#include "../build/port/runtime/core/window.h"
#include <stdlib.h>
#include "kh3ds.h"

extern void khdays_display_vblank(u32 frame);
extern void kh_display_idle(void);
extern void kh_rom_report(void);
extern void khdays_sound_bridge_event(u64 cycle);
extern int kh_app_running(void);

int kh_events_quiet; /* unser Menue steht im Bild: nur Zeit, Ton und Nachladen laufen weiter (ask.c) */
u32 kh_vblanks_lost; /* das Spiel kam laenger als ein Bild nicht vorbei */
static u64 alarm_at, next_vblank = KHDAYS_VBLANK_LINE * KHDAYS_CYCLES_PER_LINE;
static int alarm_armed;
static u32 vblank_count, dma_at_vblank, last_wait;
extern void kh_trace(const char *why, const u32 *sp, int words);

void khdays_alarm_set_after(u64 ticks) { alarm_at = khdays_clock_cycles() + ticks * 64; alarm_armed = 1; }
void khdays_alarm_clear(void) { alarm_armed = 0; }
void khdays_events_reset(void) { alarm_armed = 0; dma_at_vblank = 0; }
void khdays_events_dma_at_vblank(int channel) { dma_at_vblank |= 1u << channel; }
u32 khdays_events_vblank_count(void) { return vblank_count; }
u64 khdays_events_vblank_time(void) { return next_vblank; }

void khdays_events_update(void)
{
    const u64 now = khdays_clock_cycles();
    if (!kh_events_quiet && now >= next_vblank - KHDAYS_CYCLES_PER_FRAME + KHDAYS_VBLANK_CYCLES && now < next_vblank) {
        kh_display_idle(); /* der VBlank ist vorbei: ab hier zeigt das DS das neue Bild */
    }
    khdays_sound_bridge_event(now);
    if (alarm_armed && now >= alarm_at) {
        alarm_armed = 0;
        khdays_io_request_irq(1u << 4);
    }
    if (khdays_g3d_fifo_irq()) {
        khdays_io_request_irq(1u << 21);
    }
    while (now >= next_vblank) {
        if (kh_events_quiet) {
        } else if (now < next_vblank + KHDAYS_CYCLES_PER_FRAME) {
            khdays_display_vblank(vblank_count);
            kh_input_scan();
        } else {
            ++kh_vblanks_lost;
        }
        if (IO16(0x004) & 0x0008) {
            khdays_io_request_irq(1u << 0);
        }
        for (int channel = 0; channel < 4; ++channel) {
            if (dma_at_vblank & (1u << channel)) {
                khdays_dma_run(channel);
                if (!(IO32(0x0b8 + 12 * channel) & 0x80000000u)) {
                    dma_at_vblank &= ~(1u << channel);
                }
            }
        }
        khdays_arm7_frame();
        ++vblank_count;
        if (kh_events_quiet) last_wait = vblank_count;
        if (vblank_count - last_wait > 300) { /* fuenf Sekunden ohne eine Pause des Spiels */
            last_wait = vblank_count;
            kh_trace("Das Spiel wartet nicht mehr", (const u32 *)__builtin_frame_address(0), 400);
        }
        next_vblank += KHDAYS_CYCLES_PER_FRAME;
    }
}

static int irq_line(void) { return IO32(0x208) != 0 && (IO32(0x210) & IO32(0x214)) != 0; }

void khdays_irq_poll(void)
{
    khdays_events_update();
    while (khdays_irq_deliver()) {
    }
}

int khdays_events_in_vblank_period(void)
{
    const u64 began = next_vblank - KHDAYS_CYCLES_PER_FRAME;
    return khdays_events_in_vblank() || khdays_clock_cycles() - began < KHDAYS_VBLANK_CYCLES;
}

void khdays_wait_point(void) { khdays_runtime_wait(); }

static void report(void)
{
    static u32 scene = ~0u, last;
    const volatile u32 *now = KHDAYS_W(0x0204bda8);
    if (now[2] != scene) {
        scene = now[2];
        kh_log("Bild %u: Szene %u (Argument %u)", vblank_count, scene, now[4]);
    }
    if (vblank_count - last >= 600) {
        last = vblank_count;
        kh_log("Bild %u: das Spiel laeuft, %lu 3D-Listen", vblank_count, (unsigned long)khdays_g3d_swap_count());
        kh_rom_report();
    }
}

void khdays_runtime_wait(void)
{
    static u32 seen;
    last_wait = vblank_count;
    for (;;) {
        khdays_events_update();
        if (seen != vblank_count) {
            if (seen == 0) {
                kh_log("Die Bildschleife des Spiels ist erreicht");
            }
            seen = vblank_count;
            report();
            kh_app_running(); /* beendet das Spiel, wenn es geschlossen wird */
        }
        if (irq_line()) {
            khdays_irq_deliver();
            return;
        }
        kh_display_idle(); /* alle Handler sind gelaufen, das Spiel wartet */
        khdays_clock_sleep_until_or_woken(alarm_armed && alarm_at < next_vblank ? alarm_at : next_vblank);
    }
}

/* Das Zeitkonto (clock.c) fuer die Bildschleife des Spiels: ein Durchlauf soll im Feld zwei VBlanks dauern. Was er laenger braucht,
 * holt die Uhr danach auf; mehr als fuenf sind Laden oder ein Wechsel. */
extern void __real_OS_WaitVBlankIntr(void);
void __wrap_OS_WaitVBlankIntr(void)
{
    extern void kh_clock_owe(u64 ticks), kh_clock_forget(void);
    extern int khdays_NitroMain();
    extern unsigned char gObjSystem;
    static const char *top; /* der erste Aufruf der Schleife, ihr Anfang */
    static u32 left;
    const char *const from = __builtin_return_address(0), *const loop = (const char *)khdays_NitroMain;
    if (top == NULL && from > loop && from < loop + 0x1000) top = from;
    if (from != top) {
        __real_OS_WaitVBlankIntr();
        return;
    }
    const int system = gObjSystem;
    const u32 took = vblank_count - left, wanted = system == 1 ? 2 : 1;
    if (kh_events_quiet || system == 2 || took > wanted + 5) kh_clock_forget();
    else if (took > wanted) kh_clock_owe((took - wanted) * (u64)KHDAYS_CYCLES_PER_FRAME * 8);
    __real_OS_WaitVBlankIntr();
    left = vblank_count;
#ifdef KH_SPIKE /* Test: jeder vierte Durchlauf dauert KH_SPIKE ms laenger, wie volle Kaempfe auf der Konsole */
    {
        static u32 turn;
        if (++turn % 4 == 0) for (const u64 began = khdays_clock_cycles(); khdays_clock_cycles() - began < KH_SPIKE * 33514ull;) {}
    }
#endif
}
