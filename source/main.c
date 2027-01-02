/* Kingdom Hearts 358/2 Days auf dem New 3DS: Programmstart, Protokoll und Fehlerausgabe. */
#include <3ds.h>
#include <unistd.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "hdtext.h"
#include "../build/port/host/app/context.h"
#include "../build/port/runtime/core/clock.h"
#include "../build/port/runtime/core/io.h"
#include "../build/port/runtime/core/rom.h"
#include "../build/port/runtime/core/runtime.h"
#include "../build/port/runtime/core/threads.h"
#include "gpu.h"
#include "kh3ds.h"
#include "mods.h"

int kh_kh2_combat = 1; /* kh2_combat.c */
extern int kh_kh2_camera;  /* camera.c */
extern int kh_hd_scenes;   /* scenes.c */
extern int kh_kh2_hud;     /* hud.c */
extern int kh_show_fps;     /* display.c */
extern int kh_shadows;      /* mods.c */
extern int kh_subtitles;   /* video.c */
extern int kh_save_points, kh_two_blades;
extern int kh_climb; /* savepoint.c */
extern int kh_cloth; /* sway.cpp */
extern int kh_gifts, kh_combo_more, kh_run_speed, kh_fight_speed, kh_reversal, kh_soft_moves; /* kh2_combat.c */
extern int kh_hd_videos;   /* video.c */

extern int kh_picture_on;
static FILE *log_file;

/* Das Protokoll wird gesammelt und von einem eigenen Thread geschrieben: jeder Zugriff auf die SD-Karte haelt sonst das
 * Spiel an. Bei Fehlern und am Ende schreibt der Aufrufer selbst. */
static char waiting[2][0x4000];
static u32 waiting_size, waiting_side;
static LightLock text_lock, file_lock;
static volatile int log_thread;

void kh_log_flush(void)
{
    char *text;
    u32 size;
    if (log_file == NULL || LightLock_TryLock(&file_lock) != 0) {
        return;
    }
    LightLock_Lock(&text_lock);
    text = waiting[waiting_side];
    size = waiting_size;
    waiting_side ^= 1;
    waiting_size = 0;
    LightLock_Unlock(&text_lock);
    if (size != 0) {
        fwrite(text, 1, size, log_file);
    }
    fflush(log_file);
    LightLock_Unlock(&file_lock);
}

static void log_writer(void *unused)
{
    (void)unused;
    while (!kh_leaving) {
        for (int i = 0; i < 10 && !kh_leaving; ++i) svcSleepThread(50000000);
        if (waiting_size != 0) {
            kh_log_flush();
        }
    }
}

static void say(const char *format, va_list args)
{
    char line[256];
    vsnprintf(line, sizeof(line), format, args);
    if (!kh_picture_on) {
        puts(line);
        gfxFlushBuffers();
    }
    if (log_file != NULL) {
        char stamped[288];
        const int n = snprintf(stamped, sizeof(stamped), "%7.2f %s\n", (double)svcGetSystemTick() / SYSCLOCK_ARM11, line);
        LightLock_Lock(&text_lock);
        if (n > 0 && waiting_size + (u32)n <= sizeof(waiting[0])) {
            memcpy(waiting[waiting_side] + waiting_size, stamped, (u32)n);
            waiting_size += (u32)n;
        }
        LightLock_Unlock(&text_lock);
        if (!log_thread) {
            kh_log_flush();
        }
    }
}

void kh_log(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    say(format, args);
    va_end(args);
}

static void wait_and_exit(void)
{
    puts("\nSTART: beenden / quit\nProtokoll / log: sdmc:/3ds/khdays/log.txt");
    if (log_file != NULL) {
        kh_log_flush();
        fclose(log_file);
        log_file = NULL;
    }
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) {
            break;
        }
        gfxFlushBuffers();
        gfxSwapBuffers();
        gspWaitForVBlank();
    }
    kh_leave_hard();
}

void kh_fatal(const char *format, ...)
{
    va_list args;
    if (kh_picture_on) {
        kh_picture_on = 0;
        consoleInit(GFX_BOTTOM, NULL);
    }
    puts("\nAngehalten / Stopped:");
    va_start(args, format);
    say(format, args);
    va_end(args);
    wait_and_exit();
    __builtin_unreachable();
}

/* Ruecksprungadressen vom Stapel ins Protokoll; tools/where.py macht Namen daraus. */
void kh_trace(const char *why, const u32 *sp, int words)
{
    extern char __start_khdi[];
    char line[200];
    int n = 0, at = 0;
    for (int i = 0; i < words && n < 20; ++i) {
        const u32 v = sp[i];
        /* nur Adressen direkt hinter einem bl/blx */
        if ((v & 3) == 0 && v > 0x00100004u && v < (u32)__start_khdi) {
            const u32 call = *(const u32 *)(v - 4);
            if ((call & 0x0f000000u) == 0x0b000000u || (call & 0x0ffffff0u) == 0x012fff30u) {
                at += snprintf(line + at, sizeof(line) - (size_t)at, " %lx", v);
                ++n;
            }
        }
    }
    kh_log("%s:%s", why, n != 0 ? line : " -");
}

static void on_exception(ERRF_ExceptionInfo *info, CpuRegisters *r)
{
    static const char *const kinds[] = {"Prefetch Abort", "Data Abort", "Undefined", "VFP"};
    kh_log("Absturz: %s, pc %08lx lr %08lx sp %08lx far %08lx fsr %08lx", kinds[info->type & 3], r->pc, r->lr, r->sp,
           info->far, info->fsr);
    if ((r->pc >= 0x01ff8000 && r->pc < 0x02400000) || (r->pc >= 0x0a000000 && r->pc < 0x0a400000)) {
        kh_log("Sprung auf eine DS-Adresse: dieser Funktionszeiger wurde nicht umgelenkt");
    }
    kh_log("r0 %08lx r1 %08lx r2 %08lx r3 %08lx r4 %08lx r5 %08lx r6 %08lx r7 %08lx", r->r[0], r->r[1], r->r[2],
           r->r[3], r->r[4], r->r[5], r->r[6], r->r[7]);
    if ((r->sp & 3) == 0 && r->sp >= 0x08000000u && r->sp < 0x10000000u) {
        kh_trace("Aufrufe", (const u32 *)r->sp, 256);
    }
    kh_fatal("Bitte ein Foto davon und die Datei log.txt\nPlease take a photo and keep log.txt");
}

void kh_port_exit(int code) { kh_fatal("Ein uebernommener Teil hat angehalten (Code %d), Grund: letzte Zeile in log.txt", code); }


/* Nur zum Messen: unterbricht den Hauptfaden jede Millisekunde, damit der Emulator dessen Register sichert. */
static void profile_tick(void *unused)
{
    (void)unused;
    while (!kh_leaving) {
        svcSleepThread(1000000);
    }
}

extern int kh_camera_angle; /* camera.c */
extern int kh_language;     /* services.c */
/* sdmc:/3ds/khdays/optionen.txt; fehlt sie, wird sie mit den Vorgaben angelegt. */
static void read_options(void)
{
    static const char path[] = "sdmc:/3ds/khdays/optionen.txt";
    struct { const char *name; int *value, most; const char *help, *english; } all[] = {
        {"sprache", &kh_language, 5, "Language: 0 = by the game card, 1 English, 2 Francais, 3 Deutsch, 4 Italiano, 5 Espanol", NULL},
        {"breitbild", &kh_video.wide, 1, "3D ueber den ganzen oberen Bildschirm (1 an, 0 aus)",
         "3D across the whole top screen (1 on, 0 off)"},
        {"weiche_texturen", &kh_video.smooth, 1, "Texturen weichzeichnen (1 an, 0 aus)",
         "Smooth textures (1 on, 0 off)"},
        {"kantenglaettung", &kh_video.aa, 2, "0 aus, 1 doppelte Breite, 2 auch doppelte Hoehe (nur bei freier Leistung)",
         "Anti-aliasing: 0 off, 1 double width, 2 also double height (only when there is time left)"},
        {"figuren_licht", &kh_video.figures, 200, "Helligkeit der KH2-Figuren in Prozent (100 bis 200)",
         "Brightness of the KH2 characters in percent (100 to 200)"},
        {"kamera_winkel", &kh_camera_angle, 60, "Bildwinkel beim Spielen in Grad, 60 = wie auf dem DS (40 bis 60)",
         "Field of view in degrees, 60 = as on the DS (40 to 60)"},
        {"kh2_kampf", &kh_kh2_combat, 1, "Kampf nach Art von Kingdom Hearts II (1 an, 0 aus)",
         "Combat in the style of Kingdom Hearts II (1 on, 0 off)"},
        {"kh2_faehigkeiten", &kh_gifts, 1, "Rolle, Block, Gleiten und Lufterholung von Anfang an (1 an, 0 erst mit den Feldern von Days)",
         "Dodge roll, block, glide and air recovery from the start (1 on, 0 only with the panels of Days)"},
        {"lauf_tempo", &kh_run_speed, 200, "Lauftempo von Roxas in Prozent, 100 = wie in KH2 (100 bis 200)",
         "Running speed of Roxas in percent, 100 = as in KH2 (100 to 200)"},
        {"kampf_tempo", &kh_fight_speed, 200, "Tempo von Schlaegen und Rolle in Prozent, 100 = wie auf dem DS (100 bis 200)",
         "Speed of attacks and dodge roll in percent, 100 = as on the DS (100 to 200)"},
        {"klettern", &kh_climb, 1, "Roxas haelt sich an Kanten fest und klettert hoch (1 an, 0 aus)",
         "Roxas grabs ledges and climbs up (1 on, 0 off)"},
        {"speicherpunkt", &kh_save_points, 1, "Portale am Boden heilen und bieten das Speichern an (1 an, 0 aus)",
         "Portals on the ground heal and offer to save (1 on, 0 off)"},
        {"stoff", &kh_cloth, 2, "Maentel und Schluesselanhaenger schwingen mit: 0 aus, 1 ruhig, 2 lebhaft",
         "Coats and keychains swing: 0 off, 1 calm, 2 lively"},
        {"zwei_schwerter", &kh_two_blades, 1, "Roxas kaempft von Anfang an mit zwei Schluesselschwertern (1 an, 0 nur wo Days es vorsieht)",
         "Roxas fights with two Keyblades from the start (1 on, 0 only where Days does it)"},
        {"stellungsspiel", &kh_reversal, 2, "Reaktionskommando Stellungsspiel: 0 aus, 1 nur Daemmerlinge wie in KH2, 2 alle Gegner",
         "Reaction command Reversal: 0 off, 1 only Dusks as in KH2, 2 all enemies"},
        {"weiche_bewegungen", &kh_soft_moves, 1, "Weiche Uebergaenge zwischen Roxas' Bewegungen (1 an, 0 aus)",
         "Smooth transitions between the motions of Roxas (1 on, 0 off)"},
        {"kombo_laenge", &kh_combo_more, 3, "Schlaege mehr je Kombo (0 bis 3)",
         "Additional attacks per combo (0 to 3)"},
        {"kh2_anzeige", &kh_kh2_hud, 1, "Kommandomenue und Lebensleiste aus Kingdom Hearts II (1 an, 0 aus)",
         "Command menu and HP gauge of Kingdom Hearts II (1 on, 0 off)"},
        {"kh2_kamera", &kh_kh2_camera, 1, "Kamera und Laufen nach Kingdom Hearts II, C-Stick dreht (1 an, 0 aus)",
         "Camera and movement of Kingdom Hearts II, the C-Stick turns it (1 on, 0 off)"},
        {"kh2_modelle", &kh_kh2_models, 1, "Figuren aus Kingdom Hearts II, wenn der Ordner kh2 da ist (1 an, 0 aus)",
         "Characters of Kingdom Hearts II if the folder kh2 is there (1 on, 0 off)"},
        {"hd_szenen", &kh_hd_scenes, 1, "Zwischenszenen als HD-Video aus dem Ordner video (1 an, 0 aus)",
         "Cutscenes as HD videos from the folder video (1 on, 0 off)"},
        {"hd_videos", &kh_hd_videos, 1, "Filme aus dem Ordner video statt der des DS (1 an, 0 aus)",
         "Movies from the folder video instead of those of the DS (1 on, 0 off)"},
        {"untertitel", &kh_subtitles, 1, "Untertitel in den HD-Videos (1 an, 0 aus)",
         "Subtitles in the HD videos (1 on, 0 off)"},
        {"schatten", &kh_shadows, 1, "Bewegte Schatten der Figuren (1 an, 0 die runden wie auf dem DS)",
         "Moving shadows of the characters (1 on, 0 round ones as on the DS)"},
        {"fps_anzeige", &kh_show_fps, 1, "Kleine FPS-Anzeige auf dem Touchscreen (1 an, 0 aus)",
         "Small FPS display on the touch screen (1 on, 0 off)"},
        {"kh2_schrift", &kh_hd_text, 1, "Texte mit der Schrift aus KH2 (1 an, 0 wie auf dem DS)",
         "Texts in the font of KH2 (1 on, 0 as on the DS)"},
    };
    char line[160], name[32];
    int value;
    const int most = (int)(sizeof(all) / sizeof(all[0]));
    u32 seen = 0;
    FILE *f = fopen(path, "r");
    if (f == NULL) {
        f = fopen(path, "w");
    } else {
        while (fgets(line, sizeof(line), f) != NULL) {
            if (sscanf(line, " %31[a-z_0-9] = %d", name, &value) == 2) {
                for (int i = 0; i < most; ++i) {
                    if (strcmp(name, all[i].name) != 0) continue;
                    seen |= 1u << i;
                    if (value >= 0 && value <= all[i].most) *all[i].value = value;
                }
            }
        }
        fclose(f);
        f = seen + 1 == 1u << most ? NULL : fopen(path, "a"); /* was in einer aelteren Datei fehlt, kommt dazu */
    }
    if (f != NULL) {
        if (seen != 0) fputs("\n", f);
        for (int i = 0; i < most; ++i) {
            if (!(seen >> i & 1)) fprintf(f, "%s=%d   # %s\n", all[i].name, *all[i].value,
                                               all[i].english != NULL && kh_language != 0 && kh_language != 3 ? all[i].english : all[i].help);
        }
        fclose(f);
    }
}

int main(void)
{
    static u8 exception_stack[0x4000] __attribute__((aligned(8)));
    bool is_new = false;
    KhdaysContext *game;
    gfxInit(GSP_RGB565_OES, GSP_RGB565_OES, false);
    consoleInit(GFX_BOTTOM, NULL);
    mkdir("sdmc:/3ds", 0777);
    mkdir("sdmc:/3ds/khdays", 0777);
    read_options();
    LightLock_Init(&text_lock);
    LightLock_Init(&file_lock);
    remove("sdmc:/3ds/khdays/log_vorher.txt"); /* das Protokoll des vorigen Starts bleibt fuer die Fehlersuche */
    rename("sdmc:/3ds/khdays/log.txt", "sdmc:/3ds/khdays/log_vorher.txt");
    log_file = fopen("sdmc:/3ds/khdays/log.txt", "w");
    atexit(kh_log_flush);
    if (log_file != NULL) {
        stderr = log_file; /* Meldungen der uebernommenen Teile */
    }
    kh_log("KH Days fuer New 3DS, Teststand " __DATE__);
    APT_CheckNew3DS(&is_new);
    osSetSpeedupEnable(true);
    kh_log("Geraet: %s", is_new ? "New 3DS" : "KEIN New 3DS");
    threadOnException(on_exception, exception_stack + sizeof(exception_stack), WRITE_DATA_TO_HANDLER_STACK);
    if (!kh_memory_map()) {
        kh_fatal("Der Speicher des DS liess sich nicht anlegen");
    }
    if (!khdays_rom_init()) {
        kh_fatal("days.nds fehlt oder ist nicht die EU- oder USA-Fassung.\ndays.nds is missing or neither the EU nor the USA copy.\nsdmc:/3ds/khdays/days.nds");
    }
    kh_mods_init();
    kh_display_init();
    khdays_clock_init();
    khdays_boot_environment();
    khdays_io_reset();
    khdays_threads_init();
    kh_sound_init();
    kh_leave_init();
    if (access("sdmc:/3ds/khdays/profil.txt", F_OK) == 0) { /* run_profile.ps1 */
        s32 priority = 0x30;
        svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
        kh_thread("Messung", profile_tick, NULL, 0x1000, priority - 5, -2);
        kh_log("Profil: Taktgeber laeuft");
    }
    {
        s32 priority = 0x30;
        svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
        log_thread = kh_thread("Protokoll", log_writer, NULL, 0x2000, priority + 1, -2) != NULL;
    }
    game = khdays_context_create(kh_run_game, NULL);
    if (game == NULL) {
        kh_fatal("Kein Speicher fuer das Spiel");
    }
    khdays_context_switch(game);
    return 0;
}
