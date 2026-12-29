/* Was das Modellsystem aus khdays-port (runtime/mods/model*.cpp) vom Rest des PC-Ports erwartet, fuer den 3DS:
 * Dateien auf der SD-Karte, Texturen fuer den Grafikchip, Schalter. */
#include <3ds.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../build/port/hal/hal.h"
#include "../build/port/runtime/core/window.h"
#include "kh3ds.h"
#include "mods.h"
#include "skin.h"

#define ROOT "sdmc:/3ds/khdays/kh2"

int kh_kh2_models = 1;
extern u32 kh_test_step; /* display.c: Testbetrieb */
void khdays_origin_want(void);

void kh_mods_init(void)
{
    if (kh_kh2_models && access(ROOT "/graphics", F_OK) != 0) {
        kh_log("KH2-Modelle: " ROOT "/graphics fehlt, es bleibt bei den Figuren von Days");
        kh_kh2_models = 0;
    }
    if (kh_kh2_models) {
        khdays_origin_want();
        kh_skin_start();
        kh_log("KH2-Modelle: an");
    }
}

int khdays_mods_find(const char *relative, char *path, int size)
{
    if (!kh_kh2_models || snprintf(path, (size_t)size, ROOT "/%s", relative) >= size) {
        return 0;
    }
    if (kh_test_step != 0 && strstr(relative, ".mdlx") != NULL) {
        kh_log("Modell: %s%s", relative, access(path, F_OK) == 0 ? " (KH2)" : "");
    }
    return access(path, F_OK) == 0;
}
int khdays_mods_started_count(void) { return 0; } /* nur fuers Vorbereiten auf einem eigenen Thread */
const char *khdays_mods_started_path(int index) { (void)index; return ""; }

/* --- Schalter und Teile, die es hier nicht gibt --- */
int khdays_textures_hd(void) { return kh_kh2_models; }
int khdays_textures_wanted(void) { return 0; }
int khdays_hud_setting(int setting) { (void)setting; return kh_kh2_models; } /* gefragt wird nur nach kh2_models */
int khdays_character_shadows_enabled(void) { return 0; }
int khdays_shadow_has_sprite(void) { return 0; }
int khdays_shadow_sprite_active(void) { return 0; }
int khdays_character_sprite_begin(const void *state) { (void)state; return 0; }
void khdays_character_sprite_end(void) {}
void khdays_texture_banks_draw_begin(const void *model) { (void)model; }
void khdays_texture_banks_draw_end(void) {}
void khdays_walk_model_draw(unsigned model) { (void)model; }
void khdays_walk_model_draw_end(void) {}
int khdays_rooms_model(const char *name, char *path, int size) { (void)name; (void)path; (void)size; return 0; }
u32 khdays_log_marks(void) { return 0; }
int khdays_characters_file(const void *c, const char *r, char *p, int n) { (void)c; (void)r; (void)p; (void)n; return 0; }
const void *khdays_characters_of_model(const char *name) { (void)name; return NULL; }
int khdays_characters_model(const char *name, char *path, int size) { (void)name; (void)path; (void)size; return 0; }

/* Eigene Figuren aus Mods gibt es nicht: khdays_characters_of_model findet keine, diese werden nie gebraucht. */
void khdays_characters_clip_mark(int number) { (void)number; }
void khdays_characters_play_none(int number) { (void)number; }
const void *khdays_characters_played(const void *c, unsigned *since, int *loop) { (void)c; (void)since; (void)loop; return NULL; }
const void *khdays_characters_action(const void *c, const char *name) { (void)c; (void)name; return NULL; }
/* Die Namen, die `switch` in bones.txt kennt (host/app/hud_settings.c) */
const char *const khdays_hud_setting_keys[] = {"hd_font", "kh2_minimap", "party_hp_sequence", "enemy_hp_sequence", "mission_panel_sequence", "information_sequence", "target_sequence", "locked_on_sequence", "notification_sequences", "heart_points_sequence", "kh2_prizes", "kh2_models", "pause_target", "information_hud", "ui_padding", "mission_panel_visibility", "mission_panel_anchor", "mission_panel_pause_anchor"};

/* --- Der Takt des Spiels (scripts/game_link.c) --- */
extern unsigned gObjSystem[];
extern unsigned char gPauseMode;
unsigned khdays_link_frame(void) { return ((volatile unsigned *)gObjSystem)[2]; }
double khdays_link_frame_seconds(void)
{
    const unsigned mode = *(const volatile unsigned char *)gObjSystem;
    return mode == 2 ? 1.0 / 60.0 : mode == 1 ? 3.0 / 60.0 : 2.0 / 60.0;
}
int khdays_link_paused(void) { return *(const volatile unsigned char *)&gPauseMode == 1; }

/* --- Texturen --- */
typedef struct Picture {
    char *name;
    int width, height, ready, dead;
    uint32_t *changing; /* bleibt fuer die, die sich aendern (Gesichter) */
    uint32_t *shown; /* was davon beim Grafikchip liegt, alle Stufen hintereinander */
    C3D_Tex tex;
} Picture;
#define PICTURES 192
static Picture pictures[PICTURES];
static int npictures;

static u32 swizzle(u32 x, u32 y)
{
    u32 at = 0;
    for (u32 b = 0; b < 3; ++b) {
        at |= (x >> b & 1) << (2 * b) | (y >> b & 1) << (2 * b + 1);
    }
    return at;
}

/* Eine Stufe der Textur; die oberste Zeile zuerst, wie decode() in gpu.c */
static void level(Picture *p, void *to, const uint32_t *rgba, u32 w, u32 h)
{
    static u8 order[64];
    if (order[63] == 0) {
        for (u32 i = 0; i < 64; ++i) order[i] = (u8)swizzle(i & 7, i >> 3);
    }
    for (u32 y = 0; y < h; ++y) {
        const u32 row = (y >> 3) * w * 8;
        for (u32 x = 0; x < w; ++x) {
            const u32 at = row + (x >> 3) * 64 + order[(y & 7) << 3 | (x & 7)], c = rgba[y * w + x];
            if (p->tex.fmt == GPU_RGBA8) {
                ((u32 *)to)[at] = __builtin_bswap32(c);
            } else if (p->tex.fmt == GPU_RGB8) {
                u8 *const o = (u8 *)to + at * 3;
                o[0] = (u8)(c >> 16);
                o[1] = (u8)(c >> 8);
                o[2] = (u8)c;
            } else {
                ((u16 *)to)[at] = (u16)((c >> 3 & 31) << 11 | (c >> 11 & 31) << 6 | (c >> 19 & 31) << 1 | (c >> 31));
            }
        }
    }
}

/* Halb so gross: je vier Punkte gemittelt, durchsichtige zaehlen fuer die Farbe nicht mit */
static void halve(const uint32_t *from, uint32_t *to, u32 w, u32 h)
{
    for (u32 y = 0; y < h; y += 2) {
        for (u32 x = 0; x < w; x += 2) {
            const u32 c[4] = {from[y * w + x], from[y * w + x + 1], from[(y + 1) * w + x], from[(y + 1) * w + x + 1]};
            u32 a = 0, r = 0, g = 0, b = 0;
            for (int i = 0; i < 4; ++i) {
                const u32 k = c[i] >> 24;
                a += k;
                r += (c[i] & 255) * k;
                g += (c[i] >> 8 & 255) * k;
                b += (c[i] >> 16 & 255) * k;
            }
            *to++ = a == 0 ? c[0] & 0xffffff : (a + 2) / 4 << 24 | b / a << 16 | g / a << 8 | r / a;
        }
    }
}

/* Mit kleineren Stufen: sonst flimmert eine ferne Figur, und jeder Punkt kostet den Grafikchip einen Speicherzugriff */
static void fill(Picture *p, const uint32_t *rgba)
{
    u32 w = (u32)p->width, h = (u32)p->height;
    uint32_t *half = p->tex.maxLevel > 0 ? malloc(w * h) : NULL;
    level(p, p->tex.data, rgba, w, h);
    for (int n = 1; n <= p->tex.maxLevel; ++n) {
        u32 size;
        void *const to = C3D_Tex2DGetImagePtr(&p->tex, n, &size);
        if (half == NULL) {
            memset(to, 0, size);
            continue;
        }
        halve(n == 1 ? rgba : half, half, w, h);
        w /= 2;
        h /= 2;
        level(p, to, half, w, h);
    }
    free(half);
    C3D_TexFlush(&p->tex);
}

/* Ein Gesicht hat sich geaendert, meist nur die Lider: alles neu zu rechnen haelt das Spiel ein ganzes Bild lang auf.
 * Nur das geaenderte Rechteck, in jeder Stufe auf ganze Kacheln erweitert. */
static void refresh(Picture *p)
{
    static u8 order[64];
    const u32 w = (u32)p->width, h = (u32)p->height;
    u32 x0 = w, x1 = 0, y0 = h, y1 = 0, lw = w, lh = h;
    uint32_t *at = p->shown;
    const int first = !p->ready && p->dead == 0 && at[w * h + w * h / 2 - 1] == 0x01020304u;
    if (order[63] == 0) {
        for (u32 i = 0; i < 64; ++i) order[i] = (u8)swizzle(i & 7, i >> 3);
    }
    for (u32 y = 0; y < h; ++y) {
        const uint32_t *a = p->changing + y * w, *b = at + y * w;
        if (!first && memcmp(a, b, w * 4) == 0) continue;
        u32 l = 0, e = w;
        if (!first) {
            while (a[l] == b[l]) ++l;
            while (a[e - 1] == b[e - 1]) --e;
        }
        x0 = l < x0 ? l : x0;
        x1 = e > x1 ? e : x1;
        y0 = y < y0 ? y : y0;
        y1 = y + 1;
        memcpy(at + y * w, a, w * 4);
    }
    at[w * h + w * h / 2 - 1] = 0;
    if (y1 == 0) return;
    for (int n = 0;; ++n) {
        u32 size;
        void *const to = p->tex.maxLevel > 0 ? C3D_Tex2DGetImagePtr(&p->tex, n, &size) : p->tex.data;
        uint32_t *const next = at + lw * lh;
        x0 &= ~7u;
        y0 &= ~7u;
        x1 = (x1 + 7) & ~7u;
        y1 = (y1 + 7) & ~7u;
        for (u32 y = y0; y < y1; ++y) {
            for (u32 x = x0; x < x1; ++x) {
                const u32 k = (y >> 3) * lw * 8 + (x >> 3) * 64 + order[(y & 7) << 3 | (x & 7)], c = at[y * lw + x];
                if (p->tex.fmt == GPU_RGBA8) {
                    ((u32 *)to)[k] = __builtin_bswap32(c);
                } else {
                    ((u16 *)to)[k] = (u16)((c >> 3 & 31) << 11 | (c >> 11 & 31) << 6 | (c >> 19 & 31) << 1 | (c >> 31));
                }
            }
        }
        if (n >= p->tex.maxLevel) break;
        for (u32 y = y0; y < y1; y += 2) {
            for (u32 x = x0; x < x1; x += 2) {
                const u32 c[4] = {at[y * lw + x], at[y * lw + x + 1], at[(y + 1) * lw + x], at[(y + 1) * lw + x + 1]};
                u32 a = 0, r = 0, g = 0, b = 0;
                for (int i = 0; i < 4; ++i) {
                    const u32 k = c[i] >> 24;
                    a += k;
                    r += (c[i] & 255) * k;
                    g += (c[i] >> 8 & 255) * k;
                    b += (c[i] >> 16 & 255) * k;
                }
                next[y / 2 * (lw / 2) + x / 2] = a == 0 ? c[0] & 0xffffff : (a + 2) / 4 << 24 | b / a << 16 | g / a << 8 | r / a;
            }
        }
        at = next;
        lw /= 2;
        lh /= 2;
        x0 /= 2;
        y0 /= 2;
        x1 /= 2;
        y1 /= 2;
    }
    C3D_TexFlush(&p->tex);
}

static int power(int n) { return n >= 8 && n <= 1024 && (n & (n - 1)) == 0; }

/* Fehlte beim letzten Mal Speicher (oder ein Platz)? Fragt model_load.cpp nach jeder Textur. */
static int short_of;
int kh_mods_short(void);
int kh_mods_short(void)
{
    const int was = short_of;
    short_of = 0;
    return was;
}

static int add(const char *name, int width, int height, const uint32_t *rgba, int changing)
{
    Picture *p;
    int blended = 0;
    int free_one = npictures;
    for (int i = 0; i < npictures; ++i) {
        if (pictures[i].name == NULL) {
            free_one = i;
        } else if (!pictures[i].dead && strcmp(pictures[i].name, name) == 0) {
            return i;
        }
    }
    if (free_one == PICTURES || !power(width) || !power(height)) {
        kh_log("KH2-Modelle: Textur %s (%dx%d) geht nicht", name, width, height);
        short_of = free_one == PICTURES;
        return -1;
    }
    for (int i = 0; rgba != NULL && i < width * height; ++i) {
        const u32 a = rgba[i] >> 24;
        blended |= a > 8 && a < 248 ? 1 : a < 248 ? 2 : 0;
    }
    p = &pictures[free_one];
    if (!(width > 8 && height > 8 ? C3D_TexInitMipmap : C3D_TexInit)(&p->tex, (u16)width, (u16)height, changing || (blended & 1) ? GPU_RGBA8 : blended ? GPU_RGBA5551 : GPU_RGB8)) { /* 15 Bit gaben Stufen in den dunklen Maenteln */
        kh_log("KH2-Modelle: kein Speicher fuer Textur %s (%dx%d)", name, width, height);
        short_of = 1;
        return -1;
    }
    C3D_TexSetFilter(&p->tex, GPU_LINEAR, GPU_LINEAR);
    C3D_TexSetFilterMipmap(&p->tex, GPU_LINEAR);
    C3D_TexSetLodBias(&p->tex, -0.5f);
    C3D_TexSetWrap(&p->tex, GPU_REPEAT, GPU_REPEAT);
    if (changing) {
        p->changing = calloc((size_t)(width * height), 4);
        p->shown = linearAlloc((size_t)(width * height) * 6); /* anderthalb Mal: alle Stufen und das Kennzeichen am Ende */
        if (p->changing == NULL || p->shown == NULL) {
            free(p->changing);
            linearFree(p->shown);
            C3D_TexDelete(&p->tex);
            p->changing = NULL;
            p->shown = NULL;
            short_of = 1;
            return -1;
        }
        p->shown[width * height + width * height / 2 - 1] = 0x01020304u;
    }
    p->name = strdup(name);
    p->width = width;
    p->height = height;
    p->ready = 0;
    if (!changing) {
        p->changing = NULL;
        p->shown = NULL;
        fill(p, rgba);
        p->ready = 1;
    }
    if (free_one == npictures) ++npictures;
    return free_one;
}

int khdays_textures_add(const char *name, int width, int height, const uint8_t *rgba)
{
    const int id = add(name, width, height, (const uint32_t *)rgba, 0);
    free((void *)rgba); /* der PC-Port behaelt sie; hier liegt die Textur schon beim Grafikchip */
    return id;
}
int khdays_textures_add_changing(const char *name, int width, int height, uint32_t info)
{
    (void)info;
    return add(name, width, height, NULL, 1);
}
uint32_t *khdays_textures_change_begin(int id) { return pictures[id].changing; }
void khdays_textures_change_end(int id) { pictures[id].ready = 0; }

C3D_Tex *kh_mods_texture(int id)
{
    Picture *p;
    if (id < 0 || id >= npictures || pictures[id].name == NULL) {
        return NULL;
    }
    p = &pictures[id];
    if (!p->ready && p->changing != NULL) { /* zwischen zwei Bildern: der Grafikchip liest sie gerade nicht */
        if (p->shown != NULL) {
            refresh(p);
        } else {
            fill(p, p->changing);
        }
        p->ready = 1;
    }
    return &p->tex;
}

/* Eine Textur, die seit Sekunden in keinem Bild mehr vorkam. Ihr Platz wird erst frei, wenn keine Liste mehr ihre Nummer traegt. */
static void delete_picture(void *picture)
{
    Picture *p = picture;
    C3D_TexDelete(&p->tex);
    free(p->changing);
    linearFree(p->shown);
    free(p->name);
    memset(p, 0, sizeof(*p));
}

void kh_mods_texture_drop(int id)
{
    if (id >= 0 && id < npictures && pictures[id].name != NULL && !pictures[id].dead) {
        pictures[id].dead = 1;
        kh_later(delete_picture, &pictures[id]);
    }
}

/* Reicht der Speicher fuer noch ein Modell? */
int kh_mods_space(void)
{
    extern u32 __ctru_heap_size;
    const u32 heap = __ctru_heap_size - (u32)mallinfo().uordblks, linear = linearSpaceFree();
    int slots = PICTURES - npictures;
    for (int i = 0; i < npictures; ++i) {
        slots += pictures[i].name == NULL;
    }
    return heap > 3u << 20 && linear > 9u << 20 && slots >= 12;
}

/* Fuers Protokoll: belegter Heap und freier Grafikspeicher in KB */
void kh_mods_memory(u32 *heap, u32 *linear)
{
    *heap = (u32)mallinfo().uordblks / 1024;
    *linear = linearSpaceFree() / 1024;
}

/* --- Bodenschatten -------------------------------------------------------------------------------- */

extern u32 khdays_events_vblank_count(void);
int kh_shadows = 1; /* optionen.txt */
extern void ShadowVolume_Draw(void *volume);
static struct Ground { const void *node; float at[3]; u32 seen, drawn; } ground[48];

/* Das Spiel legt den runden Schatten einer Figur an ihren Platz auf dem Boden. Zeichnet dort eine KH2-Figur, bekommt sie
 * stattdessen ihren eigenen (kh_shadow_floor); alle anderen behalten den runden. */
void khdays_character_shadow(const void *volume, const void *node)
{
    const s32 *const pos = volume;
    const u32 now = khdays_events_vblank_count();
    struct Ground *g = NULL;
    for (int i = 0; i < 48 && (g == NULL || g->node != node); ++i) {
        if (ground[i].node == node || g == NULL || now - ground[i].seen > now - g->seen) g = &ground[i];
    }
    if (g->node != node) {
        g->node = node;
        g->drawn = now - 1000;
    }
    for (int i = 0; i < 3; ++i) g->at[i] = (float)pos[i] / 4096.0f;
    g->seen = now;
    if (!kh_shadows || now - g->drawn > 8) ShadowVolume_Draw((void *)volume);
}

/* Der Boden unter der Figur, die bei x, z steht (Weltpunkte): 1 und seine Hoehe */
int kh_shadow_floor(float x, float z, float *y)
{
    const u32 now = khdays_events_vblank_count();
    struct Ground *best = NULL;
    float least = 0.5f;
    for (int i = 0; i < 48 && kh_shadows; ++i) {
        const float dx = ground[i].at[0] - x, dz = ground[i].at[2] - z, d = dx * dx + dz * dz;
        if (ground[i].node == NULL || now - ground[i].seen > 4 || d >= least) continue;
        least = d;
        best = &ground[i];
    }
    if (best == NULL) return 0;
    best->drawn = now;
    *y = best->at[1];
    return 1;
}

/* Kamera und Grundstellung jeder 3D-Liste, so wie das Spiel sie abschickt: ohne sie wissen die KH2-Figuren nicht, wo sie stehen. */
extern s32 NNS_G3dGlb[];
extern void khdays_g3d_frame_camera(const s32 *projection, const s32 *camera);
extern void khdays_g3d_flush_base(const s32 *base, int in_projection);
extern void __real_NNS_G3dGlbFlush(void);
extern void __real_NNS_G3dGlbFlushP(void);

static void tell_camera(int in_projection)
{
    khdays_g3d_frame_camera(NNS_G3dGlb + 0x08 / 4, NNS_G3dGlb + 0x4c / 4);
    khdays_g3d_flush_base(NNS_G3dGlb + 0x94 / 4, in_projection);
}

void __wrap_NNS_G3dGlbFlush(void)
{
    tell_camera(0);
    __real_NNS_G3dGlbFlush();
}

void __wrap_NNS_G3dGlbFlushP(void)
{
    tell_camera(1);
    __real_NNS_G3dGlbFlushP();
}
