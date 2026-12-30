/* Tasten und Touchscreen: DS-Belegung, das Circle Pad dient zusaetzlich als Steuerkreuz. */
#include <3ds.h>
#include <stdio.h>
#include "kh3ds.h"

static u32 held, before;
static int x_pressed;
extern void kh_sticks_scan(u32 keys); /* camera.c */
extern int kh2_prompt_kind(void); /* kh2_combat.c: X gehoert gerade dem Reaktionskommando */

int kh_input_take_x(void)
{
    const int x = x_pressed;
    x_pressed = 0;
    return x;
}

static touchPosition touch;
u32 kh_input_extra; /* Tests: Schritte, waehrend das Spiel fuer einen Film steht */
int kh_input_films;
u32 kh_input_held(void) { return held; }

/* Fuer Tests: sdmc:/3ds/khdays/bilder/tasten.txt mit Zeilen "Bild Tasten(hex) Dauer [x y]" (x, y: DS-Touchpunkt) */
static struct { unsigned at, keys, length; int x, y; } steps[1024];
static int count = -1;

/* Fernsteuerung (tools/play.py): neue Schritte, gezaehlt ab dem Bild `base` */
void kh_input_steps(FILE *f, u32 base)
{
    char line[80];
    FILE *films = fopen("sdmc:/3ds/khdays/bilder/filme.txt", "r"); /* Schritte zaehlen auch in Filmen weiter */
    kh_input_films = films != NULL;
    if (films != NULL) fclose(films);
    count = 0;
    base += kh_input_extra;
    while (count < 1024 && fgets(line, sizeof(line), f) != NULL) {
        if (sscanf(line, "%u %x %u %d %d", &steps[count].at, &steps[count].keys, &steps[count].length, &steps[count].x,
                   &steps[count].y) >= 3) {
            steps[count++].at += base;
        }
    }
}

static void scripted(u32 frame)
{
    if (count < 0) {
        FILE *f = fopen("sdmc:/3ds/khdays/bilder/tasten.txt", "r");
        char line[80];
        count = 0;
        while (f != NULL && count < 1024 && fgets(line, sizeof(line), f) != NULL) {
            if (sscanf(line, "%u %x %u %d %d", &steps[count].at, &steps[count].keys, &steps[count].length, &steps[count].x,
                       &steps[count].y) >= 3) {
                ++count;
            }
        }
        if (f != NULL) {
            fclose(f);
        }
    }
    for (int i = 0; i < count; ++i) {
        if (frame >= steps[i].at && frame < steps[i].at + steps[i].length) {
            held |= steps[i].keys;
            if (steps[i].keys & KEY_TOUCH) {
                touch.px = (u16)(steps[i].x * 5 / 4);
                touch.py = (u16)(steps[i].y * 5 / 4);
            }
        }
    }
}

/* KH2: das Steuerkreuz bedient das Kommandomenue, gelaufen wird mit dem Circle Pad. kh2_combat.c holt die
 * Richtungen ab, solange der Spieler Roxas steuert; in Menues und Gespraechen bekommt sie weiter das Spiel. */
/* ZL und ZR, seit dem letzten Abholen gedrueckt */
static u32 zlr;

u32 kh_input_take_zlr(void)
{
    const u32 k = zlr;
    zlr = 0;
    return k;
}

static u32 deck_until, scans, cross_at;
static u32 cross;

u32 kh_input_take_cross(void)
{
    const u32 k = cross;
    cross = 0;
    deck_until = scans + 6;
    return k;
}

static void scan_cross(void)
{
    const u32 k = held & 0xf0, fresh = k & ~(before & 0xf0);
    ++scans;
    if (scans >= deck_until) {
        cross = 0;
        return;
    }
    if (fresh) {
        cross |= fresh;
        cross_at = scans + 18;
    } else if ((k & 0xc0) && scans >= cross_at) {
        cross |= k & 0xc0;
        cross_at = scans + 7;
    }
}

void kh_input_scan(void)
{
    extern u32 khdays_events_vblank_count(void);
    hidScanInput();
    before = held;
    held = hidKeysHeld();
    hidTouchRead(&touch);
    scripted(khdays_events_vblank_count() + kh_input_extra);
    kh_sticks_scan(held);
    scan_cross();
    zlr |= held & ~before & (KEY_ZL | KEY_ZR);
    if (kh2_prompt_kind() < 0) {
        x_pressed = 0;
    } else if ((held & ~before & KEY_X) && !(held & KEY_L)) { /* mit L ist X ein Kurzbefehl */
        x_pressed = 1;
    }
    if ((held & (KEY_L | KEY_R | KEY_START)) == (KEY_L | KEY_R | KEY_START)) {
        extern void kh_quit(void);
        kh_quit();
    }
}

/* KEYINPUT: aktiv 0; Bits 0-9 liegen auf dem 3DS genauso (A B SELECT START rechts links hoch runter R L) */
u16 khdays_input_keyinput(void)
{
    u32 k = held & (scans < deck_until ? 0x30fu : 0x3ffu);
    k |= (held & KEY_CPAD_RIGHT) ? KEY_DRIGHT : 0;
    k |= (held & KEY_CPAD_LEFT) ? KEY_DLEFT : 0;
    k |= (held & KEY_CPAD_UP) ? KEY_DUP : 0;
    k |= (held & KEY_CPAD_DOWN) ? KEY_DDOWN : 0;
    return (u16)(~k & 0x3ff);
}
u16 khdays_input_xy(void)
{
    return (u16)(0x2c00 & ~(((held & KEY_X) && (kh2_prompt_kind() < 0 || (held & KEY_L)) ? 0x400 : 0) | (held & KEY_Y ? 0x800 : 0)));
}
int khdays_input_touch(int *x, int *y)
{
    *x = (int)touch.px * 4 / 5;
    *y = (int)touch.py * 4 / 5;
    return (held & KEY_TOUCH) != 0 && *x >= 0 && *x < 256 && *y >= 0 && *y < 192;
}
