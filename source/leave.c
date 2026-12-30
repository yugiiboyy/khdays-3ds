/* HOME-Taste, Zuklappen und Beenden.
 * HOME: aptMainLoop haelt den Hauptfaden an, solange das HOME-Menue vorn ist. Ton und Uhr des Spiels stehen so lange still.
 * Beenden: libctru gibt am Ende den Speicher frei. Liefen unsere Faeden dann noch, stuerzten sie ab; darum enden sie vorher geordnet. */
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include "kh3ds.h"

extern int kh_sound_output(void), kh_display_again;
extern void kh_sound_away(int on), kh_voice_stop(void), kh_video_stop(void), kh_2d_wait(void), khdays_net_end(void), kh_clock_skip(u64 ticks);
extern void kh_log_flush(void), __appExit(void);

volatile int kh_leaving;  /* alle Faeden sollen enden */
u64 kh_away_ticks;        /* Zeit, die das Spiel insgesamt hinter dem HOME-Menue stand */
static volatile int quit, away;
static aptHookCookie cookie;
static struct { Thread thread; LightEvent *wake; const char *name; } known[10];
static int count;

void kh_quit(void) { quit = 1; }

/* Faden, der bis zum Ende laeuft; wake: worauf er wartet */
Thread kh_thread(const char *name, void (*run)(void *), void *wake, unsigned stack, int priority, int core)
{
    Thread t = threadCreate(run, NULL, stack, priority, core, false);
    if (t != NULL && count < (int)(sizeof(known) / sizeof(known[0]))) {
        known[count].thread = t;
        known[count].wake = wake;
        known[count++].name = name;
    }
    return t;
}

static void hook(APT_HookType type, void *unused)
{
    (void)unused;
    if (type == APTHOOK_ONSUSPEND || type == APTHOOK_ONSLEEP) {
        away = 1;
        kh_sound_away(1);
    }
}

void kh_leave_init(void) { aptHook(&cookie, hook, NULL); }

/* Kommt nach dem Schliessen nicht zurueck: wer HOME drueckt und ein anderes Programm startet, nimmt uns den Grafikchip, und
 * jedes weitere Bild (in Filmen, Fragen, Menues) wuerde ewig darauf warten. */
int kh_app_running(void)
{
    const u64 before = svcGetSystemTick();
    int on;
    on = aptMainLoop() && !quit;
#ifdef KH_HOME_TEST /* stellt das HOME-Menue nach: home.txt mit den Sekunden, 0 beendet das Spiel */
    {
        static u32 calls;
        FILE *f = ++calls % 15 == 0 ? fopen("sdmc:/3ds/khdays/bilder/home.txt", "r") : NULL;
        if (f != NULL) {
            int seconds = 0;
            if (fscanf(f, "%d", &seconds) != 1) seconds = 1;
            fclose(f);
            remove("sdmc:/3ds/khdays/bilder/home.txt");
            if (seconds == 0) { /* wie beim Schliessen im HOME-Menue: das Kennzeichen von libctru, damit aptExit denselben Weg geht */
                **(volatile u32 **)((u32)aptMainLoop + 0x54) |= 0x400;
                on = aptMainLoop();
            } else {
                hook(APTHOOK_ONSUSPEND, NULL);
                svcSleepThread(seconds * 1000000000ll);
            }
        }
    }
#endif
    if (away) {
        const u64 gone = svcGetSystemTick() - before;
        away = 0;
        kh_away_ticks += gone;
        kh_clock_skip(gone);
        kh_display_again = 1; /* beide Schirme neu */
        kh_sound_away(0);
        kh_log("HOME-Menue oder zugeklappt: %.1f s, %s", (double)gone / SYSCLOCK_ARM11, on ? "weiter geht es" : "Ende");
    }
    if (!on) kh_leave();
    return 1;
}

/* Abmelden und Schluss. aptExit legt in __system_retAddr den letzten Schritt ab (APT_CloseApplication): ohne ihn wartet das
 * HOME-Menue ewig auf das Ende. libctru ruft ihn sonst nach dem Freigeben des Speichers auf, in dem hier aber unser Stapel liegt. */
void kh_leave_hard(void)
{
    extern void (*__system_retAddr)(void);
    __appExit();
#ifndef KH_NO_CLOSE /* Gegenprobe */
    if (__system_retAddr != NULL) __system_retAddr();
#endif
    svcExitProcess();
}

void kh_leave(void)
{
    const u64 began = svcGetSystemTick();
    int left = 0;
    kh_log("Beenden: der Reihe nach");
    khdays_net_end(); /* sagt den Mitspielern Bescheid */
    kh_voice_stop();
    kh_video_stop();
    kh_2d_wait();
    kh_leaving = 1;
    __dmb();
    for (int i = 0; i < count; ++i) {
        if (known[i].wake != NULL) LightEvent_Signal(known[i].wake);
    }
    for (int i = 0; i < count; ++i) {
        if (R_FAILED(threadJoin(known[i].thread, 2000000000ull))) {
            kh_log("Beenden: %s haengt", known[i].name);
            ++left;
        }
    }
    if (left == 0 && kh_sound_output()) ndspExit();
    kh_log("Beendet nach %.0f ms, %d Faeden geordnet zu Ende", (double)(svcGetSystemTick() - began) / CPU_TICKS_PER_MSEC, count - left);
    kh_log_flush();
    if (left != 0) kh_leave_hard();
    svcSleepThread(60000000); /* das letzte Bild ist dann fertig; darauf zu warten koennte haengen */
    gfxExit();
    kh_leave_hard(); /* den Speicher holt sich das System selbst zurueck */
}
