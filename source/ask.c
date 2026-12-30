/* Pause: Fortsetzen oder Szene ueberspringen. START haelt Film oder Szene an und fragt, statt sie gleich zu beenden. */
#include <3ds.h>
#include <stdlib.h>
#include <string.h>
#include "../build/port/runtime/core/window.h"
#include "gpu.h"
#include "hud.h"
#include "kh3ds.h"
#include "slots.h"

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
extern void kh_clock_skip(u64 ticks);
extern u64 kh_away_ticks; /* hat leave.c der Uhr schon abgezogen */

/* Titelbild: seine Musik kommt laufend von der Karte; ohne Nachladen wiederholt sich das letzte Stueck */
extern int kh_events_quiet;
extern void khdays_irq_poll(void);

static void step(void)
{
    if (kh_events_quiet) khdays_irq_poll();
    if (kh_input_films && !kh_events_quiet) ++kh_input_extra; /* sonst zaehlt schon das Spiel */
    gspWaitForVBlank();
    kh_input_scan();
}

/* Das Bild, das gerade zu sehen ist, bleibt dahinter stehen. Antwort: die gewaehlte Zeile, -1 zurueck, -2 geht nicht */
static int ask(int prompt, int rows)
{
    KhHud h;
    static u32 shown;
    int chosen = -1;
    u32 before;
    if (!kh_picture_on || !kh_hud_ready() || !kh_gpu_ask_begin(kh_gpu_read(0))) return -2;
    memset(&h, 0, sizeof(h));
    h.over = rows;
    h.prompt = prompt;
    kh_ask_since = kh_hud_tick;
    kh_menu_sound(KH_TON_OPEN);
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
        if (fresh & (KEY_UP | KEY_DOWN)) kh_menu_sound(KH_TON_MOVE);
        if (fresh & (KEY_A | KEY_B | KEY_START)) kh_menu_sound(fresh & KEY_A ? KH_TON_OK : KH_TON_BACK);
        if (fresh & (KEY_DUP | KEY_CPAD_UP)) h.entry = 0;
        if (fresh & (KEY_DDOWN | KEY_CPAD_DOWN)) h.entry = rows - 1;
        if (fresh & KEY_A) {
            chosen = h.entry;
            break;
        }
        if (fresh & (KEY_B | KEY_START)) break;
    }
    while ((kh_input_held() & (KEY_A | KEY_B | KEY_START)) != 0 && kh_app_running()) step(); /* der Druck gehoert nicht mehr dem Spiel */
    kh_gpu_ask_end();
    kh_display_again = 1;
    return chosen;
}

/* 1: ueberspringen; ohne die Menueteile wie bisher sofort */
int kh_ask_skip(void)
{
    const int c = ask(3, 2), skip = c == 1 || c == -2;
    kh_log("Szene ueberspringen? %s", skip ? "Ja" : "Nein");
    return skip;
}

/* --- Speichermenue am Speicherpunkt --- */

static u32 pressed; /* was seit dem letzten Druck gehalten wird */

/* zeichnet, bis eine Taste neu gedrueckt ist */
static u32 next_key(const KhHud *h)
{
    static u32 shown;
    while (kh_app_running()) {
        u32 fresh;
        kh_gpu_ask(h);
        ++kh_hud_tick;
        if (kh_test_step != 0 && ++shown % 12 == 0) {
            static u16 copy[240 * 400];
            memcpy(copy, kh_gpu_read(0), sizeof(copy));
            kh_film_dump(copy, 90000 + shown);
        }
        step();
        fresh = kh_input_held() & ~pressed;
        pressed = kh_input_held();
        if (fresh & (KEY_UP | KEY_DOWN | KEY_A | KEY_B | KEY_X)) return fresh;
    }
    return KEY_B;
}

/* Rueckfrage */
static int sure(KhHud *h, int what)
{
    const int keep = h->entry;
    int yes = 0;
    h->ask = what;
    h->entry = what != 4; /* nur beim Funk ist Ja vorgewaehlt */
    for (;;) {
        const u32 k = next_key(h);
        if (k & (KEY_UP | KEY_DOWN)) kh_menu_sound(KH_TON_MOVE);
        if (k & KEY_UP) h->entry = 0;
        if (k & KEY_DOWN) h->entry = 1;
        if (k & (KEY_A | KEY_B)) kh_menu_sound((k & KEY_A) && h->entry == 0 ? KH_TON_OK : KH_TON_BACK);
        if (k & KEY_A) yes = h->entry == 0;
        if (k & (KEY_A | KEY_B)) break;
    }
    h->ask = 0;
    h->entry = keep;
    return yes;
}

/* Speichern am Portal (KH_SLOTS_PORTAL: vorher die Wahl zum Titelbildschirm), im Schloss oder am Tagesende (KH_SLOTS_SAVE)
 * und Laden im Titelbild (KH_SLOTS_LOAD, `slot` ist vorgewaehlt). Antwort: KH_SLOTS_BACK, KH_SLOTS_TITLE oder der Platz zum Laden. */
int kh_slots_menu(int kind, int slot, int *saved)
{
    extern u8 kh_ask_tint[3];
    extern int kh_save_read(void), kh_save_to(int slot, int inside), kh_save_delete(int slot);
    static const u8 violet[3] = {66, 50, 104}, green[3] = {30, 56, 44};
    const int guest = kind == KH_SLOTS_MISSION, rows = guest ? 4 : 3;
    KhHud h;
    const u64 opened = svcGetSystemTick(), before_away = kh_away_ticks;
    int answer = KH_SLOTS_BACK, begun, mine;
    *saved = 0;
    if (guest) kind = KH_SLOTS_LOAD;
    if (!kh_picture_on || !kh_hud_ready()) return KH_SLOTS_NONE;
    memset(&h, 0, sizeof(h));
    mine = kh_save_read();
    h.slot = kind == KH_SLOTS_LOAD ? slot : mine;
    if (h.slot < 0 || h.slot >= rows) h.slot = 0;
    h.guest = guest;
    kh_hud_place(kind == KH_SLOTS_PORTAL);
    memcpy(kh_ask_tint, green, 3);
    begun = kh_gpu_ask_begin(kh_gpu_read(0));
    memcpy(kh_ask_tint, violet, 3);
    if (!begun) return KH_SLOTS_NONE;
    h.load = kind == KH_SLOTS_LOAD;
    kh_events_quiet = h.load;
    h.save = kind == KH_SLOTS_PORTAL ? 1 : 2;
    pressed = kh_input_held();
    kh_menu_sound(KH_TON_OPEN);
    for (;;) {
        const u32 k = next_key(&h);
        h.note = 0;
        if (k & (KEY_UP | KEY_DOWN)) kh_menu_sound(KH_TON_MOVE);
        if (h.save == 1) {
            if (k & (KEY_UP | KEY_DOWN)) h.entry ^= 1;
            if (k & (KEY_A | KEY_B)) kh_menu_sound(k & KEY_A ? KH_TON_OK : KH_TON_BACK);
            if (k & KEY_B) break;
            if ((k & KEY_A) && h.entry == 0) h.save = 2;
            else if ((k & KEY_A) && sure(&h, 1)) {
                answer = KH_SLOTS_TITLE;
                break;
            }
            continue;
        }
        if (k & KEY_UP) h.slot = (h.slot + rows - 1) % rows;
        if (k & KEY_DOWN) h.slot = (h.slot + 1) % rows;
        if (k & KEY_B) {
            kh_menu_sound(KH_TON_BACK);
            if (kind != KH_SLOTS_PORTAL) break;
            h.save = 1;
        }
        if ((k & KEY_A) && h.load) {
            if (h.slot < 3 && kh_save_slots[h.slot].state != 1) {
                kh_menu_sound(KH_TON_NO);
                continue;
            }
            kh_menu_sound(KH_TON_OK);
            if (guest && !sure(&h, 4)) continue; /* wie im Spiel: ohne Funk kein Missionsmodus */
            answer = h.slot;
            break;
        }
        if (k & KEY_A) {
            kh_menu_sound(KH_TON_OK);
            if (kh_save_slots[h.slot].state == 0 || sure(&h, 2)) {
                const int ok = kh_save_to(h.slot, kind == KH_SLOTS_PORTAL);
                h.note = ok ? 1 : 2;
                *saved |= ok;
                kh_menu_sound(ok ? KH_TON_SAVED : KH_TON_NO);
                kh_save_read();
            }
        } else if ((k & KEY_X) && h.slot < 3 && kh_save_slots[h.slot].state != 0) {
            kh_menu_sound(KH_TON_OK);
            if (sure(&h, 3)) {
                h.note = kh_save_delete(h.slot) ? 3 : 2;
                kh_save_read();
            }
        }
    }
    while ((kh_input_held() & (KEY_A | KEY_B | KEY_X)) != 0 && kh_app_running()) step();
    kh_gpu_ask_end();
    kh_display_again = 1;
    if (!kh_events_quiet) kh_clock_skip(svcGetSystemTick() - opened - (kh_away_ticks - before_away)); /* das Spiel stand still */
    kh_events_quiet = 0;
    return answer;
}
