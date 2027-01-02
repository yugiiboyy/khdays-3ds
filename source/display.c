/* Bildausgabe: die 2D-Werke zeichnet ein zweiter Kern (fast2d.c), 3D und Zusammensetzen der Grafikchip (gpu.c).
 * Ablauf wie auf dem DS: nach dem VBlank steht der Zustand fuer das naechste Bild fest, waehrend des Bildes wird
 * gezeichnet, im naechsten VBlank geht es an den Grafikchip. */
#include <3ds.h>
#include <stdio.h>
#include <unistd.h>
#include <string.h>
#include "../build/port/runtime/core/io.h"
#include "../build/port/runtime/core/vram.h"
#include "../build/port/gpu/gpu3d.h"
#include "../build/port/runtime/core/window.h"
#include "gpu.h"
#include "skin.h"
#include "title.h"
#include "hdtext.h"
#include "kh3ds.h"

#define PIXELS (KHDAYS_SCREEN_W * KHDAYS_SCREEN_H)
#define MS(t) ((double)(t) / CPU_TICKS_PER_MSEC)

int kh_picture_on; /* ab dem ersten Bild gehoeren die Bildschirme dem Spiel */
u32 kh_test_step;  /* Inhalt von bilder/an.txt: nur jedes n-te Bild zeichnen und ablegen */
static u32 fast_until; /* zweite Zahl in an.txt: bis zu diesem Bild ungezeichnet vorspulen */
extern int kh_fast;
extern u64 kh_idle_ticks;
extern unsigned khdays_vram_generation;
extern void kh_clock_skip(u64 ticks), kh_clock_owe(u64 ticks);
extern u64 kh_caught_up;

/* Der Zustand, zu dem ein Bild gehoert. */
static struct Job {
    u8 io[0x1070] __attribute__((aligned(4))), palette[0x800], oam[0x800];
    KhdaysGpuInput in;
    KhLayers a, b;
    KhHud hud;
} job;
static KhdaysGpu2dState states[2];
static KhLayers buffers[KH_BUFFERS][2];
static u16 labels[KH_BUFFERS][KH_LABEL_W * KH_LABEL_H];
static LightEvent work, done;
static Thread worker_thread;
static int running, pending;
static u64 ticks2d;
extern u64 kh_geometry_ticks; /* io_regs.c */
extern void kh_mods_memory(u32 *heap, u32 *linear);
extern u64 kh_model_ticks[5];  /* models.cpp */
extern u32 kh_geometry_words;
extern u64 kh_prepare_ticks;       /* gpu.c */
static u32 redrawn;
static KhLayers shown_a, shown_b; /* die zuletzt fertigen Ebenen: gelten weiter, solange der 2D-Kern noch zeichnet */
static KhHud shown_hud;
static u8 io3d[0x1070] __attribute__((aligned(4))); /* Register zum 3D des laufenden Bildes, auch wenn das 2D nachhinkt */
static volatile int overrun; /* das Bild ist um, waehrend der 2D-Kern noch zeichnet: ab jetzt aendert das Spiel den Bildspeicher */
static u32 torn; /* deshalb verworfene Bilder */
static u32 late;      /* Bilder, in denen das 2D nicht rechtzeitig fertig war */
static int slot[2]; /* welcher der beiden Puffer das letzte Bild des Werks haelt */

/* Pruefsumme ueber alles, was ein Werk liest: unveraendert heisst, das letzte Bild gilt weiter. */
static u32 sum_words(u32 h, const void *data, u32 bytes)
{
    const u32 *p = data;
    for (u32 n = bytes / 16; n != 0; --n, p += 4) {
        h = (h ^ p[0]) * 0x01000193u;
        h = (h ^ p[1]) * 0x01000193u;
        h = (h ^ p[2]) * 0x01000193u;
        h = (h ^ p[3]) * 0x01000193u;
        h ^= h >> 17;
    }
    return h;
}

static u32 engine_sum(int engine)
{
    static const u8 areas[2][4] = {{KHDAYS_AREA_ABG, KHDAYS_AREA_AOBJ, KHDAYS_AREA_ABGEXT, KHDAYS_AREA_AOBJEXT},
                                   {KHDAYS_AREA_BBG, KHDAYS_AREA_BOBJ, KHDAYS_AREA_BBGEXT, KHDAYS_AREA_BOBJEXT}};
    const u8 *io = job.io + engine * 0x1000;
    const u32 dispcnt = *(const u32 *)io;
    u32 h = 0x811c9dc5u ^ (u32)states[engine].win_y[0] ^ (u32)states[engine].win_y[1] << 8;
    if (engine == 0) h ^= (u32)job.hud.deck << 8 ^ (u32)job.hud.gauge << 20 ^ (u32)(job.hud.menu != 0) << 21 ^ (u32)(job.hud.over != 0) << 22;
    h ^= (u32)job.hud.blue << 23 ^ (u32)(engine == 1 && job.hud.title && kh_title_loaded()) << 24;
    h ^= dispcnt; /* DISPSTAT und VCOUNT (+4) laufen mit und zaehlen nicht */
    h = sum_words(h, io + 0x08, 0x50) ^ *(const u16 *)(io + 0x6c);
    h = sum_words(h, job.palette + engine * 0x400, 0x400);
    h = sum_words(h, job.oam + engine * 0x400, 0x400);
    if (engine == 0 && (dispcnt >> 16 & 3) == 2) {
        return sum_words(h, job.in.bank[dispcnt >> 18 & 3], PIXELS * 2);
    }
    for (int a = 0; a < 4; ++a) {
        const u32 pages = khdays_vram_area_size[areas[engine][a]] / KHDAYS_VRAM_PAGE;
        for (u32 n = 0; n < (pages ? pages : 1); ++n) {
            const u8 *page = job.in.vram->page[areas[engine][a]][n];
            h = page != NULL ? sum_words(h, page, KHDAYS_VRAM_PAGE) : (h ^ n) * 0x01000193u;
        }
    }
    return h;
}

static void draw_2d(void)
{
    const u64 began = svcGetSystemTick();
    for (int e = 1; e >= 0; --e) { /* zuerst Werk B, meist der Touchscreen: der ist so immer rechtzeitig fertig */
        static u32 last[2];
        static int dropped[2];
        static Kh2dResult results[2];
        KhLayers *l = e ? &job.b : &job.a;
        const u32 sum = engine_sum(e);
        const int same = sum == last[e];
        if (!same) {
            slot[e] ^= 1;
        }
        *l = buffers[slot[e]][e];
        if (same) {
            khdays_gpu2d_skip_frame(&job.in, &states[e], e);
        } else {
            kh_2d_objects_only = e == 1 && job.hud.title ? kh_title_under() : NULL;
            Kh2dResult made;
            kh_2d_engine(&job.in, &states[e], e, l->back, l->front, &made, e ? NULL : &job.hud, job.hud.blue, l->label);
#ifdef KH_SLOW_2D /* Test: so lange braucht der 2D-Kern der Konsole */
            svcSleepThread(KH_SLOW_2D * 1000000ll);
#endif
            ++redrawn;
            if (overrun && dropped[e] < 3 && engine_sum(e) != sum) { /* halb alt, halb neu gezeichnet: das vorige Bild bleibt stehen */
                ++dropped[e];
                ++torn;
                slot[e] ^= 1;
                *l = buffers[slot[e]][e];
                l->result = results[e];
                l->fresh = 0;
                continue;
            }
            dropped[e] = 0;
            results[e] = made;
            last[e] = sum;
        }
        l->result = results[e];
        l->fresh = !same;
    }
    ticks2d += svcGetSystemTick() - began;
}

static void worker(void *unused)
{
    (void)unused;
    for (;;) {
        LightEvent_Wait(&work);
        if (kh_leaving) return;
        draw_2d();
        LightEvent_Signal(&done);
    }
}

static struct { u32 dispcnt; u16 bright, power; } mode_2d[2]; /* Anzeigeart der zuletzt fertigen Ebenen */

void kh_2d_wait(void)
{
    if (running == 1) {
        LightEvent_Wait(&done);
        running = 2; /* fertig, noch nicht gezeigt */
    }
}

extern int kh_display_again;

/* Ist das 2D fertig? Wartet nur kurz; beim Umschalten bis zum Ende, damit 2D und 3D zusammenpassen. */
static int ready_2d(void)
{
    if (running == 1) {
        int whole = kh_test_step != 0 || !kh_picture_on || kh_display_again;
        for (int e = 0; e < 2 && !whole; ++e) {
            const u8 *now = job.io + e * 0x1000;
            /* nur was 2D und 3D neu zusammensetzt: Betriebsart, 3D statt BG0, Anzeigeart, Speicherbank. Beim Blenden bringt jede Ebene
             * ihre Helligkeit mit; dort Bild fuer Bild zu warten hielt das Spiel um ein Zehntel seiner Zeit an. */
            whole = ((*(const u32 *)now ^ mode_2d[e].dispcnt) & 0x000f010fu) != 0;
        }
        whole |= *(const u16 *)(job.io + 0x304) != mode_2d[0].power;
        if (whole) {
            LightEvent_Wait(&done);
        } else if (LightEvent_WaitTimeout(&done, 300000) != 0) {
            ++late;
            overrun = 1;
            return 0;
        }
        running = 2;
    }
    for (int e = 0; e < 2; ++e) {
        mode_2d[e].dispcnt = *(const u32 *)(job.io + e * 0x1000);
        mode_2d[e].bright = *(const u16 *)(job.io + e * 0x1000 + 0x6c);
    }
    mode_2d[0].power = *(const u16 *)(job.io + 0x304);
    return 1;
}

void kh_display_init(void)
{
    static const int cores[] = {2, 1};
    s32 priority = 0x30;
    for (int n = 0; n < KH_BUFFERS; ++n) {
        for (int e = 0; e < 2; ++e) {
            buffers[n][e].back = linearAlloc(PIXELS * 2);
            buffers[n][e].label = labels[n];
            buffers[n][e].front = e == 0 ? linearAlloc(PIXELS * 4) : NULL;
            if (buffers[n][e].back == NULL || (e == 0 && buffers[n][e].front == NULL)) {
                kh_fatal("Kein Speicher fuer die Bildebenen");
            }
        }
    }
    LightEvent_Init(&work, RESET_ONESHOT);
    LightEvent_Init(&done, RESET_ONESHOT);
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    for (int i = 0; i < 2 && worker_thread == NULL; ++i) {
        if (i == 1) APT_SetAppCpuTimeLimit(80); /* nur der New 3DS hat Kern 2; Kern 1 gehoert dem System */
        worker_thread = kh_thread("2D", worker, &work, 0x4000, priority - 1, cores[i]);
        if (worker_thread != NULL) {
            kh_log("2D zeichnet auf Kern %d", cores[i]);
        }
    }
    if (worker_thread == NULL) {
        kh_log("Kein zweiter Kern: 2D zeichnet der Hauptkern");
    }
}

/* Steht das fertige Titelbild? Szene 1, und Ov000_MenuFadeInState hat seinen Block (data_ov000_0205ac20) eingerichtet. */
static int title_ready(void)
{
    extern int khdays_overlay_loaded(int id);
    extern u32 data_ov000_0205ac20;
    const u32 p = data_ov000_0205ac20;
    return ((const volatile u32 *)KHDAYS_W(0x0204bda8u))[2] == 1 && khdays_overlay_loaded(0) && p >= 0x0a000000u && p < 0x0a3f0000u && (p & 3) == 0 &&
           *(const volatile int *)(p + 0x4c3c) == 1;
}

/* Ueberblenden: das Spiel nimmt mit DISPCAPCNT das Bild auf, mischt es in den folgenden mit dem neuen und zeigt dabei die
 * Speicherbank statt des Werks (DISPCNT 2). Hier wird das Werk weiter gezeichnet, und der Grafikchip mischt. */
static void step_mix(void)
{
    volatile u32 *const capture = (volatile u32 *)(khdays_io_host + 0x64);
    const u32 c = *capture;
    const int bank = (*(const u32 *)khdays_io_host >> 16 & 3) == 2;
    static int taken; /* so viele Bilder gilt die Aufnahme noch, bis das Mischen beginnt */
    taken -= taken > 0;
    if (c >> 31) {
        const int eva = (int)(c & 31) > 16 ? 16 : (int)(c & 31), both = (c >> 30 & 1) && eva < 16;
        *capture = c & 0x7fffffffu;
        if (!both) {
            if ((c >> 24 & 1) == 0 && (*(const u16 *)(khdays_io_host + 0x304) & 0x8000) && (c >> 30 & 1)) {
                kh_mix_grab = 1;
                kh_mix_keep = 1;
                kh_mix = bank;
                taken = 10;
#ifdef KH_MIX_TRACE
                kh_log("Mischen: Aufnahme %08lx, Bank %d", c, bank);
#endif
            }
        } else {
            if (!kh_mix && taken == 0) {
                kh_mix_grab = 1;
                kh_mix_keep = 1;
            }
            kh_mix = 1;
            kh_mix_keep *= (float)(16 - eva) / 16.0f;
#ifdef KH_MIX_TRACE
            kh_log("Mischen: %d von 16, Bank %d, Rest %.2f", eva, bank, (double)kh_mix_keep);
#endif
        }
    } else {
        if (bank && taken > 0) kh_mix = 1;
        if (!bank) {
            kh_mix = 0;
            kh_mix_keep = 1;
        }
    }
}

static void start_picture(void)
{
    pending = 0;
    memcpy(io3d, khdays_io_host, sizeof(io3d));
    if (running == 1) { /* der 2D-Kern zeichnet noch am vorigen Bild: dieses laesst er aus */
        if (kh_test_step == 0 && kh_picture_on) return;
        kh_2d_wait();
    }
    memcpy(job.io, khdays_io_host, sizeof(job.io));
    if (kh_mix && (*(const u32 *)job.io >> 16 & 3) == 2) *(u32 *)job.io ^= 3u << 16;
    memcpy(job.palette, (const void *)0x0d000000, sizeof(job.palette));
    memcpy(job.oam, (const void *)0x0f000000, sizeof(job.oam));
    job.in.io = job.io;
    job.in.palette = job.palette;
    job.in.oam = job.oam;
    job.in.vram = khdays_vram_pages();
    for (int b = 0; b < 4; ++b) {
        job.in.bank[b] = khdays_vram_bank(b);
    }
    kh_hud_take(&job.hud, &job.in);
    job.hud.title = title_ready();
#ifdef KH_TITLE_TRACE
    if (job.hud.title) {
        static int n;
        if (n++ % 100 == 0) {
            for (int e = 0; e < 2; ++e) {
                const u16 *r = (const u16 *)(job.io + e * 0x1000);
                int seen = 0, blend = 0;
                for (int i = 0; i < 128; ++i) {
                    const u16 *o = (const u16 *)(job.oam + e * 0x400) + 4 * i;
                    if ((o[0] & 0x300) != 0x200) {
                        ++seen, blend += (o[0] >> 10 & 3) == 1;
                        if (seen < 14) kh_log("Titel %d Objekt %d: %04x %04x %04x", e, i, o[0], o[1], o[2]);
                    }
                }
                kh_log("Titel Werk %d: DISPCNT %08lx BG %04x %04x %04x %04x BLD %04x %04x %04x MASTER %04x WIN %04x %04x POW %04x Objekte %d, mischend %d", e,
                       *(const u32 *)r, r[4], r[5], r[6], r[7], r[0x28], r[0x29], r[0x2a], r[0x36], r[0x24], r[0x25], *(const u16 *)(job.io + 0x304), seen, blend);
            }
        }
    }
#endif
    overrun = 0;
    if (worker_thread != NULL) {
        running = 1;
        LightEvent_Signal(&work);
    } else {
        draw_2d();
        running = 2;
    }
}

void kh_display_idle(void)
{
    if (pending) {
        start_picture();
    }
}

/* --- Testbetrieb: nur wenn sdmc:/3ds/khdays/bilder/an.txt existiert ------------------------------- */

static int live;

static void test_mode(void)
{
    static int known;
    if (!known) {
        FILE *f = fopen("sdmc:/3ds/khdays/bilder/an.txt", "r");
        known = 1;
        if (f != NULL) {
            if (fscanf(f, "%lu %lu %d", &kh_test_step, &fast_until, &live) < 1) {
                kh_test_step = 0;
            }
            fclose(f);
        }
    }
}

static u32 live_until, live_every, live_seen;

static void dump(u32 frame)
{
    static uint16_t copy[240 * 720];
    char name[64];
    FILE *f;
    memcpy(copy, kh_gpu_read(0), 240 * 400 * 2);
    memcpy(copy + 240 * 400, kh_gpu_read(1), 240 * 320 * 2);
    snprintf(name, sizeof(name), "sdmc:/3ds/khdays/bilder/%05lu.raw", (unsigned long)frame);
    f = fopen(name, "wb");
    if (f != NULL) {
        fwrite(copy, 1, sizeof(copy), f);
        fclose(f);
    }
}

/* fast2d.c gegen den Referenz-Zeichner: einmal ohne 3D, einmal mit einem weissen. */
static void check(u32 frame, const KhdaysGpu2dState before[2])
{
    static uint16_t want[PIXELS];
    static uint32_t white[PIXELS];
    static int reports;
    for (int kind = 0; kind < 3; ++kind) {
        const int engine = kind == 2;
        const KhLayers *l = engine ? &job.b : &job.a;
        KhdaysGpu2dState s = before[engine];
        int wrong = 0, first = -1;
        if ((l->result.bright & 31) != 0 && l->result.bright >> 14 != 0) {
            continue;
        }
        if (kind == 1) {
            if (!l->result.has3d) {
                continue;
            }
            memset(white, 0, sizeof(white));
            for (int i = 0; i < PIXELS; ++i) white[i] = 0x1f3f3f3f;
        }
        job.in.layer3d = kind == 1 ? white : NULL;
        khdays_gpu2d_frame(&job.in, &s, engine, NULL, want);
        for (int i = 0; i < PIXELS; ++i) {
            const u32 front = l->result.has3d ? l->front[i] : 0, back = l->back[i];
            int bad = 0;
            for (int k = 0; k < 3; ++k) {
                const int under = kind == 1 && (i % 256 + l->result.hofs3d) >= 0 && (i % 256 + l->result.hofs3d) < 256
                                      ? 255 : (int)(back >> (11 - 5 * k) & 31) * 255 / 31;
                const int f = (int)(front >> (24 - 8 * k) & 255), w = (int)(want[i] >> (5 * k) & 31) * 255 / 31;
                int got = f + under * (255 - (int)(front & 255)) / 255;
                got = got > 255 ? 255 : got;
                bad |= got - w > 10 || w - got > 10;
            }
            if (bad) {
                first = first < 0 ? i : first;
                ++wrong;
            }
        }
        if (wrong && reports < 40) {
            ++reports;
            kh_log("Vergleich Bild %lu Werk %c%s: %d Punkte anders, zuerst (%d,%d) Soll %04x Ist %04x/%08lx; DISPCNT %08lx "
                   "BLD %04x %04x %04x", frame, engine ? 'B' : 'A', kind == 1 ? " mit 3D" : "", wrong, first % 256,
                   first / 256, want[first], l->back[first], l->result.has3d ? l->front[first] : 0,
                   *(const u32 *)(job.io + engine * 0x1000), *(const u16 *)(job.io + engine * 0x1000 + 0x50),
                   *(const u16 *)(job.io + engine * 0x1000 + 0x52), *(const u16 *)(job.io + engine * 0x1000 + 0x54));
        }
    }
    job.in.layer3d = NULL;
}

/* Fernsteuerung: am vereinbarten Bild anhalten, bis befehl.txt eine neue Nummer traegt. Erste Zeile "Nummer Bilder Abstand". */
static void live_wait(u32 frame)
{
    extern void kh_input_steps(FILE *f, u32 base);
    u64 last = svcGetSystemTick();
    FILE *f = fopen("sdmc:/3ds/khdays/bilder/fertig.tmp", "w");
    if (f != NULL) {
        fprintf(f, "%lu %lu\n", live_seen, frame);
        fclose(f);
        remove("sdmc:/3ds/khdays/bilder/fertig.txt");
        rename("sdmc:/3ds/khdays/bilder/fertig.tmp", "sdmc:/3ds/khdays/bilder/fertig.txt");
    }
    for (;;) {
        char line[80];
        u32 number, frames, every;
        f = fopen("sdmc:/3ds/khdays/bilder/befehl.txt", "r");
        if (f != NULL) {
            if (fgets(line, sizeof(line), f) != NULL && sscanf(line, "%lu %lu %lu", &number, &frames, &every) == 3 &&
                number != live_seen) {
                live_seen = number;
                live_until = frame + frames;
                live_every = every;
                kh_input_steps(f, frame + 1);
                fclose(f);
                kh_clock_skip(svcGetSystemTick() - last);
                return;
            }
            fclose(f);
        }
        svcSleepThread(30000000);
        kh_clock_skip(svcGetSystemTick() - last);
        last = svcGetSystemTick();
    }
}

/* Muss der Grafikchip ueberhaupt etwas tun? Das 3D kommt nur jedes zweite Bild neu, der untere Schirm steht meist still. */
static u32 shown_sum[2];
static int title_cover;
int kh_display_again = 1; /* beide Schirme neu zeichnen: ein Film oder das HOME-Menue lag darauf */

static u32 screen_sum(int engine, const KhdaysG3dList *list)
{
    const KhLayers *l = engine ? &shown_b : &shown_a;
    u32 h = 0x811c9dc5u ^ (u32)shown_hud.title << 4 ^ (u32)title_cover << 5 ^ (u32)(mode_2d[0].power >> 15) << 15 ^ (u32)l->result.has3d << 1 ^ (u32)l->result.bright << 16;
    h = (h ^ (u32)l->result.hofs3d) * 0x01000193u;
    if (kh_show_fps && ((mode_2d[0].power & 0x8000) != 0) == (engine != 0)) h ^= (u32)(kh_fps << 8 | kh_fps_3d) * 0x85ebca6bu; /* unten */
    if (engine == 0) {
        h = sum_words(h, &shown_hud, sizeof(shown_hud) & ~15u);
        if (l->result.has3d) {
            h ^= (list != NULL ? list->serial : 0) * 0x9e3779b1u ^ *(const u16 *)(io3d + 0x60);
            h = sum_words(h, io3d + 0x340, 0x80);
        }
    }
    return h;
}

/* --- Der VBlank ------------------------------------------------------------------------------------ */

/* Bilder je wirklicher Sekunde, fuer die Anzeige auf dem Touchscreen; ein neuer Wert zeichnet ihn neu */
int kh_show_fps = 1, kh_fps = 60, kh_fps_3d = 30;

static void count_fps(void)
{
    static u64 since;
    static u32 n, lists, last;
    const u64 now = svcGetSystemTick();
    const KhdaysG3dList *const list = khdays_g3d_shown();
    if (list != NULL && list->serial != last) {
        last = list->serial;
        ++lists;
    }
    ++n;
    if (now - since < SYSCLOCK_ARM11) return;
    if (now - since < 2 * (u64)SYSCLOCK_ARM11) {
        kh_fps = (int)((double)n * SYSCLOCK_ARM11 / (double)(now - since) + 0.5);
        kh_fps_3d = (int)((double)lists * SYSCLOCK_ARM11 / (double)(now - since) + 0.5);
    }
    since = now;
    n = lists = 0;
}

static void first_picture(void)
{
    kh_log("Erstes Bild: ab jetzt gehoeren beide Bildschirme dem Spiel (Ende: L+R+START)");
    kh_picture_on = 1;
    gfxSetDoubleBuffering(GFX_TOP, true);
    gfxSetDoubleBuffering(GFX_BOTTOM, true);
    if (!kh_gpu_init()) {
        kh_fatal("Der Grafikchip liess sich nicht einrichten");
    }
    extern int kh_hud_ready(void);
    extern void kh_tones_load(void);
    kh_hud_ready(); /* jetzt, nicht erst beim Oeffnen des Lademenues: dort stockten Bild und Musik */
    kh_tones_load();
}

void khdays_display_vblank(u32 frame)
{
    static u64 spent, waited, since, longest, halted;
    static u32 halts;
    extern u32 kh_vblanks_lost;
    static u32 drawn, busy, quiet, lists, last_list;
    static float gpu;
    static KhdaysGpu2dState before[2];
    static int unshown[2];
    u64 began = svcGetSystemTick(), took;
    test_mode();
    count_fps();
    step_mix();
    extern int kh_gpu_release(void);
    const int released = kh_gpu_release();
    kh_display_idle();
    if (running != 0) {
        if (ready_2d()) {
            shown_a = job.a;
            shown_b = job.b;
            shown_hud = job.hud;
            if (shown_a.fresh) kh_text_show(0);
            if (shown_b.fresh) kh_text_show(1);
            running = 0;
        }
        waited += svcGetSystemTick() - began;
        if (!kh_picture_on) {
            first_picture();
        }
        const KhdaysG3dList *const list = khdays_g3d_shown();
        title_cover = kh_title_step(((const volatile u32 *)KHDAYS_W(0x0204bda8u))[2] == 1, shown_hud.title, frame);
        const u32 sum_a = screen_sum(0, list), sum_b = screen_sum(1, NULL);
        shown_a.fresh |= unshown[0];
        shown_b.fresh |= unshown[1];
        extern int kh_fade_in;
        const int all = kh_test_step != 0 || kh_display_again || kh_fade_in > 0;
        const int draw_a = all || kh_mix && kh_mix_keep < 1 || shown_a.fresh || sum_a != shown_sum[0] || shown_hud.menu || shown_hud.over;
        const int draw_b = all || shown_b.fresh || sum_b != shown_sum[1];
        ++kh_hud_tick;
        /* Neues 3D kommt nur jedes zweite Bild. Aendert sich dazwischen nur das 2D, wartet es die 1/60 s bis zum naechsten
         * 3D-Bild: sonst zeichnete der Grafikchip dieselbe Szene zweimal und kaeme in Kaempfen nicht nach. */
        static int just;
        const int hold = released || just && (draw_a || draw_b) && !all && shown_a.result.has3d && list != NULL && list->serial == last_list &&
                         !shown_hud.menu && !shown_hud.over;
        just = 0;
        if (hold) {
            unshown[0] |= shown_a.fresh;
            unshown[1] |= shown_b.fresh;
            ++quiet;
        } else if (!draw_a && !draw_b) {
            ++quiet;
        } else if (kh_gpu_present(&shown_a, &shown_b, &shown_hud, (mode_2d[0].power & 0x8000) != 0, list, io3d, khdays_vram_pages(),
                           khdays_vram_generation, draw_a, draw_b)) {
            kh_display_again = 0;
            kh_fade_in -= kh_fade_in > 0;
            ++drawn;
            just = 1;
            lists += list != NULL && list->serial != last_list;
            last_list = list != NULL ? list->serial : 0;
            gpu += kh_gpu_time();
            unshown[0] = unshown[1] = 0;
            if (draw_a) shown_sum[0] = sum_a;
            if (draw_b) shown_sum[1] = sum_b;
        } else {
            unshown[0] |= shown_a.fresh; /* beim naechsten Mal nachholen */
            unshown[1] |= shown_b.fresh;
            ++busy;
        }
        shown_a.fresh = shown_b.fresh = 0;
        if (kh_test_step != 0) {
            check(frame, before);
            dump(frame);
        }
    }
    if (live && frame >= live_until) {
        const u64 waiting = svcGetSystemTick();
        live_wait(frame); /* haelt die Spieluhr selbst an */
        began += svcGetSystemTick() - waiting;
    }
    { /* In einer Gruppe wartet das Feld auf die anderen Spieler, waehrend noch die Karte oben liegt */
        extern int Session_IsActive(void), khdays_overlay_loaded(int id);
        if (khdays_overlay_loaded(22) && Session_IsActive()) *(u16 *)(khdays_io_host + 0x304) |= 0x8000;
    }
    khdays_g3d_set_widen(kh_video.wide && (*(const u16 *)(khdays_io_host + 0x304) & 0x8000) ? 1.25f : 1.0f);
    khdays_g3d_vblank(); /* die naechste Liste gehoert zum naechsten Bild */
    kh_fast = frame + 1 < fast_until;
    pending = !kh_fast && (kh_test_step == 0 || (live ? frame + 1 == live_until || (live_every != 0 && (frame + 1) % live_every == 0)
                                                               : (frame + 1) % kh_test_step == 0));
    memcpy(before, states, sizeof(before));
    took = svcGetSystemTick() - began;
    spent += took;
    longest = took > longest ? took : longest;
    if (took > 4 * (u64)CPU_TICKS_PER_MSEC) {
        halted += took - 4 * (u64)CPU_TICKS_PER_MSEC;
        ++halts;
        kh_clock_skip(took - 4 * (u64)CPU_TICKS_PER_MSEC);
        if (took < 60 * (u64)CPU_TICKS_PER_MSEC) kh_clock_owe(took - 4 * (u64)CPU_TICKS_PER_MSEC); /* clock.c holt es auf */
    }
    if (drawn + busy + quiet >= (kh_test_step != 0 ? 20u : 300u)) {
        const double n = drawn + busy + quiet;
        const u64 now = svcGetSystemTick();
        kh_log("Zeichnen: 2D %.1f ms, Hauptkern %.1f ms (davon Warten %.1f, Listen %.1f), Grafikchip %.1f ms; %lu gezeichnet, %lu zu spaet, "
               "%.1f neue 3D-Bilder/s; %.1f ms je Bild, davon %.1f frei; %lu Werke neu; Geometrie %.1f ms, %lu Woerter",
               MS(ticks2d) / n, MS(spent) / n, MS(waited) / n, MS(kh_prepare_ticks) / n, drawn ? (double)gpu / drawn : 0.0, drawn, busy,
               lists * 1000.0 / MS(now - since),
               MS(now - since) / n, MS(kh_idle_ticks) / n, redrawn, MS(kh_geometry_ticks) / n, (u32)(kh_geometry_words / n));
        if (kh_model_ticks[4] != 0) {
            const double d = (double)kh_model_ticks[4];
            kh_log("KH2-Figuren: %.2f je Bild; je Figur Pose %.2f ms (davon Bewegung %.2f), Abgeben %.2f, Rest %.2f; Kern 2 %.2f ms, "
                   "%lu Ecken, gewartet %.2f", d / n, MS(kh_model_ticks[0]) / d, MS(kh_model_ticks[3]) / d, MS(kh_model_ticks[2]) / d,
                   MS(kh_model_ticks[1]) / d, MS(kh_skin_ticks) / d, (u32)(kh_skin_verts / d), MS(kh_skin_waited) / d);
            extern unsigned long long kh_sway_ticks;
            kh_log("Stoff: %.2f ms je Bild", MS(kh_sway_ticks) / n);
            kh_sway_ticks = 0;
            kh_skin_ticks = kh_skin_waited = 0;
            kh_skin_verts = 0;
            u32 heap, linear;
            kh_mods_memory(&heap, &linear);
            kh_log("Speicher: Heap %lu KB belegt, Grafikspeicher %lu KB frei", heap, linear);
            memset(kh_model_ticks, 0, sizeof(kh_model_ticks));
        }
        kh_log("Takt: %lu Bilder ausgefallen, 2D %lu mal spaeter (%lu verworfen), Uhr %lu mal angehalten (%.0f ms), laengster VBlank %.1f ms, aufgeholt %.0f ms", kh_vblanks_lost, late, torn, halts,
               MS(halted), MS(longest), MS(kh_caught_up));
        kh_caught_up = 0;
        kh_vblanks_lost = halts = late = torn = 0;
        halted = longest = 0;
        kh_geometry_ticks = 0;
        kh_geometry_words = 0;
        redrawn = 0;
        since = now;
        kh_idle_ticks = 0;
        spent = waited = ticks2d = 0;
        drawn = busy = quiet = lists = 0;
        kh_prepare_ticks = 0;
        gpu = 0;
    }
}
