/* Pause: Fortsetzen oder Szene ueberspringen. START haelt Film oder Szene an und fragt, statt sie gleich zu beenden. */
#include <3ds.h>
#include <stdlib.h>
#include <string.h>
#include "../build/port/runtime/core/window.h"
#include "gpu.h"
#include "hud.h"
#include "kh3ds.h"

extern u32 kh_input_held(void);
extern u32 kh_input_extra;
extern int kh_input_films;
extern int kh_hud_ready(void);
extern int kh_display_again;
extern u32 kh_test_step;
extern void kh_film_dump(const u16 *picture, u32 frame);
extern int kh_app_running(void);
extern int kh_picture_on;
extern u32 kh_ask_since; /* hud.c */

static void step(void)
{
    if (kh_input_films) ++kh_input_extra;
    gspWaitForVBlank();
    kh_input_scan();
}

/* Das Bild, das gerade zu sehen ist, bleibt dahinter stehen. 1: ueberspringen */
int kh_ask_skip(void)
{
    KhHud h;
    static u32 shown;
    int skip = 0;
    u32 before;
    if (!kh_picture_on || !kh_hud_ready() || !kh_gpu_ask_begin(kh_gpu_read(0))) return 1; /* ohne die Menueteile wie bisher */
    memset(&h, 0, sizeof(h));
    h.over = 2;
    h.prompt = 3;
    h.entry = 0; /* Fortsetzen */
    kh_ask_since = kh_hud_tick;
    before = kh_input_held();
    while (kh_app_running()) {
        u32 fresh;
        kh_gpu_ask(&h);
        ++kh_hud_tick;
        if (kh_test_step != 0 && ++shown % 12 == 0) { /* Bild fuer den Test */
            static u16 copy[240 * 400];
            memcpy(copy, kh_gpu_read(0), sizeof(copy));
            kh_film_dump(copy, 90000 + shown);
        }
        step();
        fresh = kh_input_held() & ~before;
        before = kh_input_held();
        if (fresh & (KEY_DUP | KEY_CPAD_UP)) h.entry = 0;
        if (fresh & (KEY_DDOWN | KEY_CPAD_DOWN)) h.entry = 1;
        if (fresh & KEY_A) {
            skip = h.entry == 1;
            break;
        }
        if (fresh & (KEY_B | KEY_START)) break;
    }
    while ((kh_input_held() & (KEY_A | KEY_B | KEY_START)) != 0 && kh_app_running()) step(); /* der Druck gehoert nicht mehr dem Spiel */
    kh_gpu_ask_end();
    kh_display_again = 1;
    kh_log("Szene ueberspringen? %s", skip ? "Ja" : "Nein");
    return skip;
}
