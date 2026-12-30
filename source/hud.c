/* Kommandomenue, Reaktionskommando und Lebensleiste aus Kingdom Hearts II (kh2/ui.bin, tools/kh2_ui.py) an der Stelle
 * der DS-Anzeige. Beschriftung und Werte kommen aus dem Spiel. Aufteilung der Leiste nach ui/kh2_hp_gauge.cpp aus
 * khdays-port (MIT): 60 KH2-HP auf 270 Grad, der Rest im Balken nach links. */
#include <3ds.h>
#include <citro3d.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../build/port/runtime/core/window.h"
#include "gpu.h"
#include "hdtext.h"
#include "hud.h"
#include "kh3ds.h"

#define FILE_NAME "sdmc:/3ds/khdays/kh2/ui.bin"
#define COMMAND 0x100
#define GAUGE 0x200
#define FACE 0x300
#define WORD 0x400
#define CAMP 0x500
#define PAUSE 0x600
#define SAVE 0x700
#define VERTS 4096
#define RAD 0.078539819f /* je HP auf dem Ring */

int kh_kh2_hud = 1;

typedef struct Corner { float x, y, u, v; u8 rgba[4]; } Corner;
typedef struct Quad { u8 blend, tex, pad[2]; Corner c[4]; } Quad;
typedef struct Frame { s16 dx, dy; u16 count, pad; Quad quad[]; } Frame;
typedef struct Clip { u16 id, frames, restart; const Frame **frame; } Clip;

static C3D_Tex textures[8], label_tex;
static u16 width[8], height[8];
static Clip clips[192];
static int nclips, loaded; /* 0 noch nicht, 1 da, -1 fehlt */
static KhVtx *verts;
static int nverts;
static struct { C3D_Tex *tex; int blend, first; } batch[96];
static int nbatch;
u32 kh_hud_tick; /* ein Schritt je VBlank (display.c) */
#define tick kh_hud_tick
static u8 advance[256];
static const char *L(const char *german, const char *english) { return kh_english() ? english : german; }
static const u8 *lines[64];
static int nlines, shown_level, shown_hp;

static u32 morton(u32 x, u32 y)
{
    return (x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3;
}

/* Leiste, Portraet und Kommandomenue stehen viel kleiner auf dem Schirm als in der Vorlage. Ohne kleinere Fassungen liest der
 * Grafikchip nur jeden dritten bis fuenften Punkt, und das wirkt pixelig: hier das Mittel aus je vier Punkten, nach Deckkraft gewichtet */
static void smaller(C3D_Tex *t)
{
    for (int l = 1; l <= t->maxLevel; ++l) {
        const u32 *a = C3D_TexGetImagePtr(t, t->data, l - 1, NULL);
        u32 *b = C3D_TexGetImagePtr(t, t->data, l, NULL);
        const u32 w = t->width >> l, h = t->height >> l;
        for (u32 y = 0; y < h; ++y) {
            for (u32 x = 0; x < w; ++x) {
                u32 sum[3] = {0}, alpha = 0;
                for (u32 k = 0; k < 4; ++k) {
                    const u32 X = x * 2 + (k & 1), Y = y * 2 + (k >> 1);
                    const u32 c = a[(Y & ~7u) * w * 2 + (X & ~7u) * 8 + morton(X & 7, Y & 7)], q = c & 255;
                    sum[0] += (c >> 24) * q;
                    sum[1] += (c >> 16 & 255) * q;
                    sum[2] += (c >> 8 & 255) * q;
                    alpha += q;
                }
                b[(y & ~7u) * w + (x & ~7u) * 8 + morton(x & 7, y & 7)] =
                    alpha == 0 ? 0 : (sum[0] / alpha) << 24 | (sum[1] / alpha) << 16 | (sum[2] / alpha) << 8 | alpha / 4;
            }
        }
    }
    C3D_TexSetFilter(t, GPU_LINEAR, GPU_LINEAR);
    C3D_TexSetFilterMipmap(t, GPU_LINEAR);
    C3D_TexSetLodBias(t, -0.35f); /* eher scharf als weich */
}

static int load(void)
{
    u32 head[3], size, nimages;
    u8 *data, *p;
    FILE *f = fopen(FILE_NAME, "rb");
    if (f == NULL) return 0;
    fseek(f, 0, SEEK_END);
    size = (u32)ftell(f);
    fseek(f, 0, SEEK_SET);
    data = malloc(size);
    if (data == NULL || fread(data, 1, size, f) != size || memcmp(data, "KHU1", 4) != 0) {
        free(data);
        fclose(f);
        return 0;
    }
    fclose(f);
    memcpy(head, data, 12);
    nimages = head[1];
    p = data + 12;
    for (u32 i = 0; i < nimages; ++i) {
        const u32 w = *(u16 *)p, h = *(u16 *)(p + 2);
        u32 *t;
        p += 4;
        if (i >= 8 || !(i < 3 ? C3D_TexInitMipmap(&textures[i], (u16)w, (u16)h, GPU_RGBA8) : C3D_TexInit(&textures[i], (u16)w, (u16)h, GPU_RGBA8))) return 0;
        C3D_TexSetFilter(&textures[i], GPU_LINEAR, GPU_LINEAR);
        t = textures[i].data;
        for (u32 y = 0; y < h; ++y) {
            for (u32 x = 0; x < w; ++x, p += 4) {
                t[(y & ~7u) * w + (x & ~7u) * 8 + morton(x & 7, y & 7)] = (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3];
            }
        }
        if (i < 3) smaller(&textures[i]);
        C3D_TexFlush(&textures[i]);
        width[i] = (u16)w;
        height[i] = (u16)h;
    }
    /* die Folgen bleiben im Speicher, die Bilder davor nicht */
    size -= (u32)(p - data);
    memmove(data, p, size);
    data = realloc(data, size);
    p = data;
    for (nclips = 0; nclips < (int)head[2] && nclips < 192; ++nclips) {
        Clip *c = &clips[nclips];
        u16 h[4];
        memcpy(h, p, 8);
        p += 8;
        c->id = h[0];
        c->frames = h[1];
        c->restart = h[2];
        c->frame = malloc(c->frames * sizeof(Frame *));
        if (c->frame == NULL) return 0;
        for (int n = 0; n < c->frames; ++n) {
            c->frame[n] = (const Frame *)p;
            p += sizeof(Frame) + c->frame[n]->count * sizeof(Quad);
        }
    }
    memcpy(advance, p, 256);
    p += 256;
    nlines = *p++;
    for (int i = 0; i < nlines && i < 64; ++i) {
        lines[i] = p;
        p += 1 + *p;
    }
    verts = linearAlloc(VERTS * sizeof(KhVtx));
    if (verts == NULL || !C3D_TexInit(&label_tex, 128, 128, GPU_RGBA5551)) return 0;
    C3D_TexSetFilter(&label_tex, GPU_LINEAR, GPU_LINEAR);
    memset(label_tex.data, 0, label_tex.size); /* bis zum ersten Text leer */
    C3D_TexFlush(&label_tex);
    kh_log("KH2-Anzeige: %lu Bilder, %d Folgen", nimages, nclips);
    return 1;
}

/* --- Zustand des Spiels ---------------------------------------------------------------------- */

typedef struct Entry { u16 key, tag; int state, hidden; } Entry;

int kh_hud_ready(void)
{
    if (loaded == 0) {
        loaded = load() ? 1 : -1;
        if (loaded < 0) kh_log("KH2-Anzeige: laedt nicht, frei %lu KB Grafik", (unsigned long)(linearSpaceFree() / 1024));
    }
    return loaded == 1;
}

static u16 cell(const KhdaysGpuInput *in, int column, int row)
{
    const u32 dispcnt = *(const u32 *)in->io, cnt = *(const u16 *)(in->io + 0x0e);
    const u32 at = (dispcnt >> 27 & 7) * 0x10000u + (cnt >> 8 & 31) * 0x800u + (u32)(row * 32 + column) * 2;
    const u8 *page = in->vram->page[KHDAYS_AREA_ABG][at / KHDAYS_VRAM_PAGE];
    return page != NULL ? *(const u16 *)(page + at % KHDAYS_VRAM_PAGE) : 0;
}

/* Zeigt die Ebene hier die Karte des Kampfbildschirms? Die Mehrheit der belegten Felder zaehlt: einzelne schreibt das
 * Spiel erst ein Bild spaeter um. Kurze Luecken (bis 10 Bilder) zaehlen nicht als weg. */
static int shows(const KhdaysGpuInput *in, const u16 *map, int x0, int x1, int y0, int y1, int *gap)
{
    int used = 0, same = 0;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const u16 want = map[y * 32 + x];
            if (want == 0) continue;
            ++used;
            same += cell(in, x, y) == want;
        }
    }
    if (used != 0 && same * 2 >= used) {
        *gap = 0;
        return 1;
    }
    return *gap < 10 ? ++*gap, 1 : 0;
}

/* Stufe und LP, wie sie die Statusseite des Menues zuletzt gezeichnet hat */
void __wrap_Ov025_DrawStatusField(void *panel, int field, u32 delta, int style, u32 *values, int animate)
{
    extern void __real_Ov025_DrawStatusField(void *panel, int field, u32 delta, int style, u32 *values, int animate);
    if (field == 2) shown_level = (int)values[0];
    if (field == 3) shown_hp = (int)values[0];
    __real_Ov025_DrawStatusField(panel, field, delta, style, values, animate);
}

static int ram(u32 p) { return p >= 0x0a000000u && p < 0x0a400000u && (p & 3) == 0; }

#define W32(p, at) (*(const u32 *)((p) + (at)))

/* Hauptmenue der Geschichte (Overlay 25); Aufbau nach runtime/menus/camp.c aus khdays-port (MIT) */
static void take_menu(KhHud *hud)
{
    extern u32 data_ov025_020b5744[], data_ov025_020b574c[];
    extern int gGameState, GameState_GetField(int field, int bits), GetLanguage(void);
    static const u8 ids[7] = {1, 2, 3, 4, 5, 6, 9};
    const u32 camp = data_ov025_020b5744[1], game = (u32)gGameState;
    u32 state, at;
    int id;
    hud->blue = 1;
    if ((GetLanguage() != 3 && GetLanguage() != 1) || data_ov025_020b574c[0] != 0 || data_ov025_020b574c[1] != 0 || !ram(camp) || !ram(game)
        || !ram(state = W32(camp, 0x959c))) {
        return;
    }
    id = (int)W32(state, 0x88);
    if (W32(state, 0x5c0) != 0) {
        if (id != 7 && id != 8) return;
        hud->menu = 3;
        hud->entry = id - 7;
    } else if (id >= 10 && id <= 13) {
        hud->menu = 2;
        hud->entry = id;
    } else {
        for (int i = 0; i < 7; ++i) {
            if (ids[i] == id) {
                hud->menu = 1;
                hud->entry = i;
            }
        }
        if (hud->menu == 0) return;
    }
    at = W32(camp, 0x4a38);
    for (int n = *(const u16 *)(camp + 0x4a40); n > 0 && ram(at); --n) {
        for (int i = 0; i < 7; ++i) {
            if (W32(at, 0xc) == ids[i] && (*(const u8 *)(at + 0x84) & 1)) hud->locked |= 1 << i;
        }
        at = W32(at, *(const u16 *)(camp + 0x4a42) + 4);
    }
    hud->day = GameState_GetField(0, 9);
    hud->munny = (int)W32(game, 8);
    hud->hearts = (int)W32(game, 0xc);
    hud->level = shown_level;
    hud->hp = shown_hp;
}

/* Game Over (Overlay 27); nach runtime/menus/retry.c aus khdays-port (MIT) */
static void take_over(KhHud *hud)
{
    extern u32 data_ov027_02084364, data_ov027_02083ee0;
    extern u8 data_0204c240;
    extern int GetLanguage(void);
    const u32 scene = data_ov027_02084364;
    int cursor;
    u32 mode;
    if ((GetLanguage() != 3 && GetLanguage() != 1) || !ram(scene) || (data_0204c240 & 4) || (W32(scene, 0x1c) & 1)) {
        return;
    }
    mode = W32(scene, 0x24);
    cursor = (int)W32(scene, 0x5d8);
    if (mode == 1) {
        hud->prompt = W32(scene, 0x5e0) != 0;
        hud->over = 2 + hud->prompt;
        hud->entry = cursor <= 0 ? 0 : cursor == 1 && hud->prompt ? 1 : hud->over - 1;
    } else if ((mode & 0x14) == 0x14) {
        hud->prompt = 2;
        hud->over = 2;
        hud->entry = data_ov027_02083ee0 != 0;
    }
}

static void take(KhHud *hud, const KhdaysGpuInput *in)
{
    extern int khdays_overlay_loaded(int id);
    extern u32 data_ov002_0207f620, data_ov002_0207f618, data_ov002_0207f624;
    extern int Ov002_GetItemResource(int id);
    extern Entry *NNS_FndGetNthListObject(void *list, u16 n);
    extern int kh2_battle(void), kh2_limit(void);
    const u32 dispcnt = *(const u32 *)in->io;
    const u8 *s, *g;
    const u16 *map;
    static u32 owner;
    static int most, gap_gauge = 10, gap_deck = 10;
    memset(hud, 0, sizeof(*hud));
    if (kh_kh2_hud && loaded == 0 && khdays_overlay_loaded(2)) {
        loaded = load() ? 1 : -1;
        if (loaded < 0) kh_log("KH2-Anzeige: " FILE_NAME " fehlt oder ist unbrauchbar, die des DS bleibt");
    }
    if (!kh_kh2_hud || loaded != 1 || (dispcnt >> 16 & 3) != 1) {
        return;
    }
    if (khdays_overlay_loaded(25)) {
        take_menu(hud);
        return;
    }
    if (khdays_overlay_loaded(27)) {
        take_over(hud);
        return;
    }
    if ( (dispcnt & 0x808) != 0x808 || !khdays_overlay_loaded(2)
        || !khdays_overlay_loaded(22) || !ram(data_ov002_0207f620) || !ram(data_ov002_0207f618)) {
        gap_gauge = gap_deck = 10;
        return;
    }
    if (ram(data_ov002_0207f624) && W32(data_ov002_0207f624, 0) != 0) { /* ein Gespraech: die Sprechblase braucht den Platz */
        gap_gauge = gap_deck = 10;
        return;
    }
    s = (const u8 *)data_ov002_0207f620;
    g = (const u8 *)data_ov002_0207f618;
    map = (const u16 *)Ov002_GetItemResource(0xb);
    if (!ram((u32)map & ~3u)) {
        return;
    }
    hud->battle = kh2_battle();
    /* nur was wirklich die Karte des Kampfbildschirms zeigt, nicht ein Menue auf derselben Ebene */
    if (shows(in, map, 24, 30, 18, 22, &gap_gauge)) {
        hud->gauge = 1;
        hud->max = *(const u16 *)(g + 0xcc);
        hud->hp = *(const u16 *)(g + 0xce);
        hud->limit = kh2_limit();
        for (int i = 0; i < 15; ++i) {
            if (s[0x32 + 2 * i] != 0xff) hud->mp += s[0x33 + 2 * i];
        }
        if (owner != data_ov002_0207f620 || hud->mp > most) {
            owner = data_ov002_0207f620;
            most = hud->mp;
        }
        hud->mp_max = most;
        hud->gauge = hud->max > 0;
    }
    hud->mode = s[1];
    if ((hud->mode < 8 || hud->mode == 9) && shows(in, map, 1, 8, 17, 22, &gap_deck)) {
        if (hud->mode == 9) { /* L gehalten: die vier Kurzbefehle */
            hud->deck = 112;
            hud->first = 2;
            hud->rows = 4;
            hud->selected = -1;
            for (int i = 0; i < 6; ++i) hud->count[i] = -1;
            for (int i = 0; i < 4; ++i) {
                const u8 *row = s + 0x440 + 16 * i;
                const u32 magic = W32(row, 4), item = W32(row, 8);
                if (*(const u16 *)row == 8 && magic != 0) hud->count[2 + i] = ((const u8 *)magic)[1];
                if (*(const u16 *)row == 3 && item != 0) hud->count[2 + i] = ((const u16 *)item)[1];
            }
        } else if (hud->mode == 0) {
            hud->deck = 128;
            hud->first = 3;
            hud->rows = 3;
            hud->selected = 3 + (s[0] > 2 ? 2 : s[0]);
            for (int i = 0; i < 6; ++i) hud->count[i] = -1;
        } else {
            hud->deck = 80;
            hud->selected = s[0];
            for (int i = 0; i < 6; ++i) {
                hud->count[i] = -1;
                if (hud->mode < 4) {
                    const int n = (hud->mode - 1) * 6 + i;
                    if (n < 15 && s[0x32 + 2 * n] != 0xff) {
                        hud->count[i] = s[0x33 + 2 * n];
                        hud->rows = i + 1;
                    }
                } else {
                    u8 *list = (u8 *)s + (hud->mode < 6 ? 0x480 : 0x498);
                    const int n = (hud->mode & 1) * 6 + i;
                    if (n < *(u16 *)(list + 8)) {
                        const Entry *e = NNS_FndGetNthListObject(list, (u16)n);
                        if (e != NULL && e->hidden == 0) hud->count[i] = e->tag & 0xff;
                        hud->rows = i + 1;
                    }
                }
            }
        }
    }
}

static int kind_of(int mode) { return mode == 0 ? 0 : mode == 9 ? 2 : 1; } /* Kommandos, Listen, Kurzbefehle */

/* Beim Wechsel zu den Listen oder Kurzbefehlen und zurueck schreibt Days Woerter und Rahmen in verschiedenen Bildern: drei Bilder lang
 * bleibt deshalb das alte Menue stehen, und im Bereich beider Menues ist vom DS nichts zu sehen */
void kh_hud_take(KhHud *hud, const KhdaysGpuInput *in)
{
    static KhHud old;
    static int left;
    take(hud, in);
    if (!hud->deck || !old.deck) {
        left = 0;
    } else if (left == 0 && kind_of(hud->mode) != kind_of(old.mode)) {
        left = 4;
    } else if (left == 0 && hud->selected != old.selected) {
        left = 3; /* auch die Auswahl ist einen Takt frueher da als ihre Woerter */
    }
    if (left > 1) {
        const int new = kind_of(hud->mode);
        --left;
        hud->mode = old.mode;
        hud->rows = old.rows;
        hud->first = old.first;
        hud->selected = old.selected;
        memcpy(hud->count, old.count, sizeof(hud->count));
        hud->deck = kind_of(hud->mode) == 1 || new == 1 ? 80 : 112;
        hud->hold = 1;
        return;
    }
    left = 0;
    old = *hud;
}

/* --- Zeichnen ------------------------------------------------------------------------------------ */

/* Die Teile aus KH2 sind auf quadratische Punkte gezeichnet: sx und sy muessen gleich sein, sonst sind sie verzerrt. Laenger
 * wird ein Rahmen nur im geraden Mittelstueck: rechts von cut kommt add dazu (in Punkten der Vorlage), ebenso ab cut2. */
typedef struct Pose { float x, y, sx, sy, turn; float tint[4]; float cut, add, cut2, add2; } Pose;

static const Pose plain = {0, 0, 1, 1, 0, {1, 1, 1, 1}, 0, 0, 0, 0};

static void put(const Pose *p, const Corner *c, int tex)
{
    KhVtx *v = &verts[nverts++];
    const float x = c->x * p->sx, y = c->y * p->sy, co = cosf(p->turn), si = sinf(p->turn);
    v->x = p->x + x * co - y * si;
    v->y = p->y + x * si + y * co;
    v->z = 0;
    v->w = 1;
    for (int i = 0; i < 4; ++i) {
        const float k = (float)c->rgba[i] * p->tint[i];
        v->rgba[i] = k >= 255.0f ? 255 : (u8)k;
    }
    v->u = c->u / (float)width[tex];
    v->v = 1.0f - c->v / (float)height[tex];
}

static int use(C3D_Tex *tex, int blend, int need)
{
    if (nverts + need > VERTS) return 0;
    if (nbatch == 0 || batch[nbatch - 1].tex != tex || batch[nbatch - 1].blend != blend) {
        if (nbatch == 96) return 0;
        batch[nbatch].tex = tex;
        batch[nbatch].blend = blend;
        batch[nbatch++].first = nverts;
    }
    return 1;
}

static const Clip *find(int id)
{
    for (int i = 0; i < nclips; ++i) {
        if (clips[i].id == id) return &clips[i];
    }
    return NULL;
}

static const Frame *frame(int id, u32 t)
{
    const Clip *c = find(id);
    if (c == NULL) return NULL;
    if (t >= c->frames) {
        t = c->restart + (t - c->frames) % (u32)(c->frames - c->restart);
    }
    return c->frame[t];
}

static float longer(const Quad *q, float x, float cut, float add)
{
    const float a = q->c[0].x, b = q->c[3].x, lo = a < b ? a : b, hi = a < b ? b : a;
    const int straight = fabsf(q->c[0].u - q->c[3].u) * 4 <= hi - lo; /* schon in der Vorlage gedehnt: das Mittelstueck */
    if (add == 0) return 0;
    return (straight && lo < cut && hi > cut ? x : (lo + hi) / 2) > cut ? add : 0;
}

/* Flaechen `from` bis vor `to` einer Folge */
static void some(int id, u32 t, const Pose *p, int from, int to)
{
    static const u8 order[6] = {0, 1, 2, 2, 1, 3};
    const Frame *f = frame(id, t);
    for (int i = from; f != NULL && i < f->count && i < to; ++i) {
        const Quad *q = &f->quad[i];
        if (!use(&textures[q->tex], q->blend, 6)) return;
        for (int k = 0; k < 6; ++k) {
            Corner c = q->c[order[k]];
            c.x += longer(q, c.x, p->cut, p->add) + longer(q, c.x, p->cut2, p->add2);
            put(p, &c, q->tex);
        }
    }
}
static void draw(int id, u32 t, const Pose *p) { some(id, t, p, 0, 999); }

/* Ring bis zum Winkel `limit` (links beginnend, im Uhrzeigersinn) */
static void ring(int id, u32 t, const Pose *p, float limit)
{
    static const u8 round[4] = {0, 1, 3, 2};
    const float quarter = 1.5707963f;
    const Frame *f = frame(id, t);
    for (int i = 0; f != NULL && i < f->count; ++i) {
        const Quad *q = &f->quad[i];
        const float mx = q->c[0].x + q->c[3].x, my = q->c[0].y + q->c[3].y;
        float a = atan2f(-my, -mx);
        int sector, n = 0;
        Corner out[8];
        if (a < 0) a += 6.2831853f;
        sector = (int)(a / quarter);
        if (sector < 3 && limit <= (float)sector * quarter) continue;
        if (sector == 3 || limit >= (float)(sector + 1) * quarter) {
            for (int k = 0; k < 4; ++k) out[n++] = q->c[round[k]];
        } else {
            const float dx = -cosf(limit), dy = -sinf(limit);
            for (int k = 0; k < 4; ++k) {
                const Corner *b = &q->c[round[k]], *e = &q->c[round[(k + 1) & 3]];
                const float sb = b->x * dy - b->y * dx, se = e->x * dy - e->y * dx;
                if (sb >= 0) out[n++] = *b;
                if ((sb >= 0) != (se >= 0)) {
                    const float m = sb / (sb - se);
                    out[n] = *b;
                    out[n].x += (e->x - b->x) * m;
                    out[n].y += (e->y - b->y) * m;
                    out[n].u += (e->u - b->u) * m;
                    out[n].v += (e->v - b->v) * m;
                    ++n;
                }
            }
        }
        if (n < 3 || !use(&textures[q->tex], q->blend, (n - 2) * 3)) continue;
        for (int k = 1; k + 1 < n; ++k) {
            put(p, &out[0], q->tex);
            put(p, &out[k], q->tex);
            put(p, &out[k + 1], q->tex);
        }
    }
}

static void bar(int id, u32 t, const Pose *p, float hp)
{
    Pose b = *p;
    if (hp <= 60) return;
    b.sx *= (hp - 60) * 0.03f;
    draw(id, t, &b);
}

/* Die Koepfe der anderen spielbaren Figuren (kh2/koepfe.bin, tools/kh_faces.py); gelesen erst, wenn eine gespielt wird */
#define HEADS "sdmc:/3ds/khdays/kh2/koepfe.bin"
static C3D_Tex head_tex;
static int head_of = -1; /* wessen Kopf in head_tex liegt; -2: keiner da */

static int played(void)
{
    extern int GetEntryField20ByIndex(int n), QueryActiveStateOrDelegate(void);
    extern int khdays_overlay_loaded(int id);
    const u32 a = khdays_overlay_loaded(22) ? (u32)GetEntryField20ByIndex(QueryActiveStateOrDelegate()) : 0;
    const int who = ram(a) ? *(const int *)(a + 0xc) : 0;
    return who == 19 ? 0 : who; /* 19: Roxas mit zwei Schwertern */
}

static int head(int who)
{
    static int asked = -1;
    u32 h[4], id = 0;
    FILE *f;
    if (asked == who) return head_of == who;
    asked = who;
    head_of = -2;
    f = fopen(HEADS, "rb");
    if (f == NULL) return 0;
    if (fread(h, 4, 4, f) == 4 && h[0] == 0x3146484b && h[2] <= 128 && h[3] <= 128) {
        const u32 bytes = h[2] * h[3] * 4;
        u8 *p = malloc(bytes);
        for (u32 i = 0; p != NULL && i < h[1]; ++i) {
            if (fread(&id, 4, 1, f) != 1 || fread(p, 1, bytes, f) != bytes) break;
            if (id != (u32)who) continue;
            if (head_tex.data == NULL && !C3D_TexInitMipmap(&head_tex, 128, 128, GPU_RGBA8)) break;
            memset(head_tex.data, 0, head_tex.size);
            for (u32 y = 0; y < h[3]; ++y) {
                for (u32 x = 0; x < h[2]; ++x) {
                    const u8 *c = p + (y * h[2] + x) * 4;
                    ((u32 *)head_tex.data)[(y & ~7u) * 128 + (x & ~7u) * 8 + morton(x & 7, y & 7)] =
                        (u32)c[0] << 24 | (u32)c[1] << 16 | (u32)c[2] << 8 | c[3];
                }
            }
            smaller(&head_tex);
            C3D_TexFlush(&head_tex);
            head_of = who;
            break;
        }
        free(p);
    }
    fclose(f);
    return head_of == who;
}

/* 72 x 84 Punkte, die Mitte des Rings bei (36, 51.7), sein Radius 30.5; in der Leiste misst er 27.5 */
static void show_head(const Pose *p, int hurt, int low)
{
    static const u8 order[6] = {0, 1, 2, 2, 1, 3};
    const float k = 27.5f / 30.5f, pulse = low ? 0.75f + 0.25f * cosf((float)(tick % 60) * 0.10472f) : 1.0f;
    if (!use(&head_tex, 0, 6)) return;
    for (int i = 0; i < 6; ++i) {
        const float x = (order[i] & 1) ? 72.0f : 0.0f, y = (order[i] & 2) ? 84.0f : 0.0f;
        KhVtx *v = &verts[nverts++];
        v->x = p->x + (x - 36.0f) * k * p->sx;
        v->y = p->y + (y - 51.7f) * k * p->sy;
        v->z = 0;
        v->w = 1;
        v->u = x / 128.0f;
        v->v = 1.0f - y / 128.0f;
        v->rgba[0] = 128;
        v->rgba[1] = v->rgba[2] = hurt ? 80 : (u8)(128.0f * pulse);
        v->rgba[3] = 128;
    }
}

static void gauge(const KhHud *h, float right)
{
    static int shown = -1, before, last_max;
    static u32 hurt, since;
    const float max = (float)h->max * 10 / 31, now = (float)h->hp * 10 / 31;
    const int low = h->hp * 4 <= h->max;
    int centre = low ? 132 : 137;
    float length = max > 60 ? (max - 60) * 3 : 0, old;
    Pose p = plain, q;
    const Frame *f;
    if (shown < 0 || last_max != h->max) {
        shown = before = h->hp;
        since = 1000;
    }
    last_max = h->max;
    if (h->hp < shown) {
        const int lost = shown - h->hp;
        if (since > 90) before = shown;
        since = 0;
        hurt = lost * 4 >= h->max ? 133 : lost * 8 >= h->max ? 134 : 135;
    } else {
        ++since;
    }
    shown = h->hp;
    if (since < 30) centre = (int)hurt;
    p.sx = p.sy = 0.6f;
    p.x = right - 28.0f;
    p.y = 160.0f;
    f = frame(GAUGE + centre, since < 30 ? since : tick);
    q = p;
    if (f != NULL) {
        q.x += (float)f->dx / 16 * p.sx; /* das Portraet schwingt mit */
        q.y += (float)f->dy / 16 * p.sy;
    }
    draw(GAUGE + centre, since < 30 ? since : tick, &p);
    p = q;
    ring(GAUGE + (low ? 122 : 121), tick, &p, max * RAD);
    old = (float)before * 10 / 31;
    if (since < 91 && before > h->hp) ring(GAUGE + 126, since, &p, old * RAD);
    if (h->hp > 0 && h->hp <= h->limit) { /* bereit fuer die Limit-Attacke: gelb */
        q.tint[0] = 3.0f;
        q.tint[2] = 0.2f;
    }
    ring(GAUGE + 128, tick, &q, now * RAD);
    bar(GAUGE + (low ? 125 : 124), tick, &p, max);
    if (since < 91 && before > h->hp) bar(GAUGE + 127, since, &p, old);
    bar(GAUGE + 129, tick, &q, now);
    q = p;
    q.turn = max >= 60 ? 4.712389f - 6.2831853f : max * RAD;
    q.x -= length * p.sx;
    draw(GAUGE + 123, 0, &q);
    if (h->mp_max > 0) { /* Ladungen aller Zauber zusammen */
        Pose m = p;
        m.y += (length > 0 ? 21.0f : 37.0f) * p.sy;
        m.x += (length > 0 ? -44.0f : -40.0f) * p.sx;
        draw(GAUGE + 119, tick, &m);
        q = m;
        q.sx *= (float)h->mp / (float)h->mp_max;
        draw(GAUGE + 115, tick, &q);
        q = m;
        q.x -= 100.0f * p.sx;
        draw(GAUGE + 120, 0, &q);
        q = m;
        q.x += 40.0f * p.sx;
        q.y -= 31.0f * p.sy;
        draw(GAUGE + 117, tick, &q);
    }
    if (played() != 0) { /* nie Roxas' Gesicht fuer jemand anderen */
        if (head(played())) show_head(&p, since < 12, low);
        return;
    }
    draw(FACE + (since < 30 ? 1 : h->hp == 0 ? 2 : low ? 0 : 3), since < 30 ? since : tick, &p);
}

static void label(int slot, int column, float x, float y)
{
    static const u8 order[6] = {0, 1, 2, 2, 1, 3};
    if (!use(&label_tex, 0, 6)) return;
    for (int k = 0; k < 6; ++k) {
        const int i = order[k];
        const float px = (i & 1) ? 64.0f : 0.0f, py = (i & 2) ? 16.0f : 0.0f;
        KhVtx *v = &verts[nverts++];
        v->x = x + px;
        v->y = y + py;
        v->z = 0;
        v->w = 1;
        memset(v->rgba, 128, 4);
        v->u = ((float)(column * 8) + px) / 128.0f;
        v->v = 1.0f - ((float)(16 + slot * 16) + py) / 128.0f;
    }
}

static KhLetter words[64];
static int nwords, label_seen;

/* dieselbe Zeile mit den Zeichen aus KH2 (hdtext.c) */
static void label_letters(int slot, int column, float x, float y)
{
    static const u8 order[6] = {0, 1, 2, 2, 1, 3};
    for (int i = 0; i < nwords; ++i) {
        const int lx = words[i].x - column * 8, ly = words[i].y - (192 - KH_LABEL_H) - 16 - slot * 16;
        float q[8];
        if (ly < -4 || ly >= 12 || lx < -4 || lx >= 80 || !kh_text_quad(&words[i], x + (float)lx, y + (float)ly, q)) continue;
        if (!use(kh_text_texture(), 0, 6)) return;
        for (int k = 0; k < 6; ++k) {
            const int a = (order[k] & 1) * 2, b = (order[k] & 2) + 1;
            verts[nverts++] = (KhVtx){q[a], q[b], 0, 1, {words[i].rgba[0], words[i].rgba[1], words[i].rgba[2], words[i].rgba[3]}, q[4 + a], q[4 + b]};
        }
    }
}

static void number(int n, float x, float y)
{
    Pose p = plain;
    p.sx = p.sy = 0.6f;
    p.y = y;
    p.x = x;
    if (n > 9) {
        draw(COMMAND + 89 + n / 10 % 10, 0, &p);
        p.x += 10 * p.sx;
        some(COMMAND + 89 + n % 10, 0, &p, 1, 99);
    } else {
        draw(COMMAND + 89 + n, 0, &p);
    }
}

static void letters(const char *t, float x, float y, float scale, u32 rgba);

static void deck(const KhHud *h, float left)
{
    static int last = -1, last_mode = -1;
    static u32 moved;
    /* Kopf, Zeile, gewaehlte Zeile, Symbol: Kommandos, im Kampf, Magie, Items */
    static const u8 set[4][4] = {{17, 11, 10, 37}, {30, 24, 23, 37}, {60, 58, 57, 0}, {51, 49, 48, 0}};
    static const u8 icons[3] = {37, 41, 39}, shortcut[4] = {65, 66, 66, 0};
    static const char *const button[4] = {"A", "X", "Y", "B"};
    const int quick = h->mode == 9;
    const u8 *look = quick ? shortcut : set[h->mode == 0 ? h->battle != 0 : h->mode < 4 ? 2 : 3];
    const int rows = h->rows > 0 ? h->rows : 1, down = 6 - (h->first + rows);
    Pose p = plain, i;
    if (last != h->selected || last_mode != h->mode) moved = tick;
    last = h->selected;
    last_mode = h->mode;
    p.sx = p.sy = 0.62f;
    p.cut = 40;
    p.add = quick ? 4 : 14; /* so breit wie bisher */
    p.x = left + 10 * p.sx;
    p.y = 96.0f + 16.0f * (float)(h->first + down) - 7.0f;
    draw(COMMAND + look[0], tick, &p);
    for (int pass = 0; pass < 2; ++pass) { /* die gewaehlte Zeile zuletzt, sie ragt ueber die anderen */
        for (int k = 0; k < rows; ++k) {
            const int slot = h->first + k, on = slot == h->selected;
            if (on != pass) continue;
            p.y = 96.0f + 16.0f * (float)(slot + down) + 8.0f;
            p.x = left + 10 * p.sx + (on ? 3.0f : 0.0f);
            draw(COMMAND + look[on ? 2 : 1], on ? tick - moved : 0, &p);
            if (on && h->mode == 0) {
                i = p;
                i.sx = i.sy = 0.55f;
                i.add = 0;
                i.x += (83 + p.add) * p.sx - 83 * i.sx;
                draw(COMMAND + icons[k], tick, &i);
            }
            if (quick) letters(button[k], p.x - 1.0f, p.y - 7.0f, 1, h->count[slot] != 0 ? 0x80808080u : 0x80404040u);
            label(slot, (h->mode != 0) + (on ? 2 : 1), p.x + (quick ? 11.0f : 3.0f), p.y - 8.0f);
            label_letters(slot, (h->mode != 0) + (on ? 2 : 1), p.x + (quick ? 11.0f : 3.0f), p.y - 8.0f);
            /* Days hat sie seit dem Start noch nie gezeigt (Infotext von Anfang an): die drei festen Woerter */
            const char *const usual[3] = {L("Angriff", "Attack"), L("Magie", "Magic"), "Items"};
            if (h->mode == 0 && k < 3 && nwords == 0 && !label_seen) letters(usual[k], p.x + 10.0f, p.y - 6.0f, 0.9f, k ? 0x40404080u : 0x80808080u);
            if (h->count[slot] >= 0) number(h->count[slot], p.x + 74.0f, p.y);
        }
    }
}

static float letters_w(const u8 *t, int n, float scale);
static void letters(const char *t, float x, float y, float scale, u32 rgba);

static void reaction(int kind, float left, float y)
{
    const char *const word[4] = {L("KONTERSCHLAG", "COUNTER"), L("STELLUNGSSPIEL", "REVERSAL"), L("DUELL", "DUEL"), L("SPEICHERN", "SAVE")};
    const char *w = word[kind & 3];
    Pose p = plain;
    p.sx = p.sy = 0.62f;
    p.cut = 40;
    p.add = (letters_w((const u8 *)w, (int)strlen(w), 1) + 13) / p.sx - 84; /* so lang wie das Wort */
    p.x = left + 20;
    p.y = y;
    draw(COMMAND + 3, tick, &p);
    letters(w, p.x + 11, y - 3.0f, 1, 0x80808080u);
}

/* --- Hauptmenue und Game Over ------------------------------------------------------------------- */

static float letters_w(const u8 *t, int n, float scale)
{
    float w = 0;
    for (int i = 0; i < n && t[i] != '\n'; ++i) w += (float)advance[t[i]];
    return w * scale / 4; /* in Vierteln */
}

static void letters_n(const u8 *t, int n, float x, float y, float sx, float sy, u32 rgba)
{
    static const u8 order[6] = {0, 1, 2, 2, 1, 3};
    const float x0 = x;
    Pose p = plain;
    for (int i = 0; i < n; ++i) {
        const float u = (float)(t[i] % 16 * 32), v = (float)(t[i] / 16 * 32); /* zwei Punkte je Einheit */
        if (t[i] == '\n') {
            x = x0;
            y += 13 * sy;
            continue;
        }
        if (!use(&textures[5], 0, 6)) return;
        p.x = x - sx;
        p.y = y - sy;
        p.sx = sx;
        p.sy = sy;
        for (int k = 0; k < 6; ++k) {
            const int e = order[k];
            Corner c = {(float)((e & 1) * 14), (float)((e >> 1) * 14), 0, 0, {(u8)(rgba >> 24), (u8)(rgba >> 16), (u8)(rgba >> 8), (u8)rgba}};
            c.u = u + 2 * c.x;
            c.v = v + 2 * c.y;
            put(&p, &c, 5);
        }
        x += (float)advance[t[i]] * sx / 4;
    }
}
static void letters(const char *t, float x, float y, float scale, u32 rgba) { letters_n((const u8 *)t, (int)strlen(t), x, y, scale, scale, rgba); }
static void middle(const char *t, float x, float y, u32 rgba) { letters(t, x - letters_w((const u8 *)t, (int)strlen(t), 1) / 2, y, 1, rgba); }
static void line(int n, float x, float y) { if (n < nlines) letters_n(lines[n] + 1, lines[n][0], x, y, 1, 1, 0x80808080u); }

static void block(float x0, float y0, float x1, float y1, u32 rgba)
{
    static const u8 order[6] = {0, 1, 2, 2, 1, 3};
    if (!use(&textures[3], 0, 6)) return;
    for (int k = 0; k < 6; ++k) {
        const int e = order[k];
        const Corner c = {(e & 1) ? x1 : x0, (e & 2) ? y1 : y0, 248, 120, {(u8)(rgba >> 24), (u8)(rgba >> 16), (u8)(rgba >> 8), (u8)rgba}};
        put(&plain, &c, 3);
    }
}

/* ein Streifen, der nach beiden Seiten auslaeuft */
static void fading(float x, float half, float y0, float y1, u32 rgba)
{
    static const u8 order[6] = {0, 1, 2, 2, 1, 3};
    const float at[4] = {x - half, x - half * 0.7f, x + half * 0.7f, x + half};
    if (!use(&textures[3], 0, 18)) return;
    for (int s = 0; s < 3; ++s) {
        for (int k = 0; k < 6; ++k) {
            const int e = order[k], n = s + (e & 1);
            const Corner c = {at[n], (e & 2) ? y1 : y0, 248, 120, {(u8)(rgba >> 24), (u8)(rgba >> 16), (u8)(rgba >> 8), n == 0 || n == 3 ? 0 : (u8)rgba}};
            put(&plain, &c, 3);
        }
    }
}

/* --- Heilen am Portal: gruenes Licht steigt um Roxas auf (savepoint.c meldet den Beginn) --- */
u32 kh_heal_since;
/* Leuchtende Flaeche (addiert): vier Ecken mit eigener Deckkraft, Reihenfolge links/rechts oben, links/rechts unten */
static void glow(const float x[4], const float y[4], u32 rgb, const float a[4])
{
    static const u8 order[6] = {0, 1, 2, 2, 1, 3};
    if (!use(&textures[3], 1, 6)) return;
    for (int k = 0; k < 6; ++k) {
        const int e = order[k];
        const Corner c = {x[e], y[e], 248, 120, {(u8)(rgb >> 16), (u8)(rgb >> 8), (u8)rgb, (u8)(a[e] < 0 ? 0 : a[e] > 255 ? 255 : a[e])}};
        put(&plain, &c, 3);
    }
}

/* weicher runder Lichtpunkt: innen hell, am Rand durchsichtig */
static void light(float x, float y, float r, u32 rgb, float a)
{
    enum { N = 8 };
    if (!use(&textures[3], 1, N * 3)) return;
    for (int i = 0; i < N; ++i) {
        for (int k = 0; k < 3; ++k) {
            const float w = (float)(i + (k == 2)) * 6.2831853f / N, d = k == 0 ? 0 : r;
            const Corner c = {x + cosf(w) * d, y + sinf(w) * d, 248, 120, {(u8)(rgb >> 16), (u8)(rgb >> 8), (u8)rgb, k == 0 ? (u8)(a > 255 ? 255 : a) : 0}};
            put(&plain, &c, 3);
        }
    }
}

static void heal_light(void)
{
    extern float kh_roxas_spot[3];
    extern volatile u32 kh_roxas_seen;
    extern u32 khdays_events_vblank_count(void);
    enum { LONG = 72, SPARKS = 14 };
    const u32 age = kh_hud_tick - kh_heal_since;
    const float x = kh_roxas_spot[0], foot = kh_roxas_spot[1], tall = foot - kh_roxas_spot[2], t = (float)age / LONG;
    if (kh_heal_since == 0 || age >= LONG || khdays_events_vblank_count() - kh_roxas_seen > 8 || tall < 6 || tall > 400) return;
    const float bright = t < 0.15f ? t / 0.15f : (1 - t) / 0.85f, top = foot - tall * 1.35f * (0.3f + 0.7f * sinf(t * 1.5707963f));
    for (int s = 0; s < 2; ++s) { /* Saeule: zur Seite und nach oben auslaufend, aussen breit, innen schmal */
        const float half = tall * (s == 0 ? 0.42f : 0.2f), a = bright * (s == 0 ? 70 : 60);
        const u32 rgb = s == 0 ? 0x20d860 : 0x90ffb0;
        const float lx[4] = {x - half, x, x - half, x}, rx[4] = {x, x + half, x, x + half}, y[4] = {top, top, foot, foot};
        const float la[4] = {0, 0, 0, a}, ra[4] = {0, 0, a, 0};
        glow(lx, y, rgb, la);
        glow(rx, y, rgb, ra);
    }
    for (int i = 0; i < SPARKS; ++i) { /* Lichtpunkte steigen auf, jeder mit eigenem Beginn, Platz und Tempo */
        const float start = (float)(i * 5 % SPARKS) / SPARKS * 0.5f, own = (t - start) / 0.5f;
        if (own <= 0 || own >= 1) continue;
        const float side = ((float)(i * 9 % SPARKS) / (SPARKS - 1) * 2 - 1) * 0.36f + sinf(own * 5 + (float)i) * 0.05f;
        const float at = foot - tall * own * (0.75f + (float)(i % 4) * 0.17f), a = (own < 0.2f ? own * 5 : (1 - own) / 0.8f) * 230;
        light(x + side * tall, at, tall * 0.075f, 0x30e070, a * 0.7f);
        light(x + side * tall, at, tall * 0.03f, 0xe0ffe8, a);
    }
}

u32 kh_ask_since; /* kh_hud_tick, als die Frage aufging */

/* "Pause" ueber der Auswahl: ein dunkles Band zwischen zwei Linien, die Buchstaben kommen nacheinander */
static void pause_band(const char *word, float x, float y)
{
    const int n = (int)strlen(word);
    const u32 age = kh_hud_tick - kh_ask_since;
    float w = 0, at;
    fading(x, 42, y - 9, y + 9, 0x0c0a1470u);
    fading(x, 42, y - 10, y - 9, 0x28109080u);
    fading(x, 42, y + 9, y + 10, 0x28109080u);
    for (int i = 0; i < n; ++i) w += letters_w((const u8 *)word + i, 1, 1.2f) + 3;
    at = x - (w - 3) / 2;
    for (int i = 0; i < n; ++i) {
        const u32 since = age > (u32)i * 5 ? age - (u32)i * 5 : 0;
        const u32 alpha = since >= 10 ? 0x80 : since * 0x80 / 10;
        if (alpha != 0) letters_n((const u8 *)word + i, 1, at, y - 7.0f, 1.2f, 1.2f, 0x80701800u | alpha);
        at += letters_w((const u8 *)word + i, 1, 1.2f) + 3;
    }
}

/* das Bild von KH2 (512 x 416) auf den ganzen oberen Bildschirm: nur fuer Verlaeufe und Streifen, die keine Form haben */
static const Pose whole = {-32, 0, 0.625f, 0.4615f, 0, {1, 1, 1, 1}, 0, 0, 0, 0};
/* sein Rahmen: gleichmaessig verkleinert, die fehlenden 181 Punkte Breite in den geraden Stuecken */
static const Pose border = {-32, 0, 0.4615f, 0.4615f, 0, {1, 1, 1, 1}, 0, 44, 300, 137};

static void digits(int first, int n, float right, float y)
{
    Pose p = plain;
    p.sx = p.sy = 0.45f;
    p.y = y;
    p.x = right;
    do {
        p.x -= 20 * p.sx;
        draw(CAMP + first + n % 10, 0, &p);
        n /= 10;
    } while (n > 0);
}

static void capsules(const char *const *words, int rows, int chosen, float y)
{
    Pose p = plain;
    p.sx = p.sy = 0.5f;
    p.add = 40;
    p.x = 128 - p.add / 2 * p.sx;
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < rows; ++i) {
            if ((i == chosen) != pass) continue;
            p.y = y + 18.5f * (float)i;
            draw(PAUSE + (pass ? 11 : 12), tick, &p);
            middle(words[i], 128, p.y - 6.0f, 0x80808080u);
        }
    }
    draw(PAUSE + 6, tick, &p); /* p steht auf der gewaehlten Zeile */
    p.x += (73 + p.add) * p.sx;
    p.add = 0;
    draw(PAUSE + 8, tick, &p);
}

static void menu_front(const KhHud *h)
{
    const char *const root[7] = {L("Tafeln", "Panels"), L("Holo-Missionen", "Holo-Missions"), L("Berichte", "Files"), L("Tutorien", "Tutorials"),
                                 L("Konfiguration", "Config"), L("Speichern", "Save"), L("Titelbildschirm", "Title Screen")};
    const char *const sub[4] = {L("Normale Missionen", "Normal Missions"), L("Herausforderungen", "Challenges"), L("Roxas' Tagebuch", "Roxas's Diary"), L("Gegnerprofile", "Enemy Profiles")};
    static const u8 help[7] = {9, 10, 12, 15, 11, 16, 17}, sub_help[4] = {18, 19, 13, 14};
    const char *const answers[2] = {L("Ja", "Yes"), L("Nein", "No")};
    const char *const *words = h->menu == 2 ? sub + (h->entry >= 12 ? 2 : 0) : root;
    const int rows = h->menu == 2 ? 2 : 7, chosen = h->menu == 3 ? 6 : h->menu == 2 ? h->entry & 1 : h->entry;
    char text[32];
    Pose p = plain;
    for (int i = 0; i < rows; ++i) {
        const float y = 36.0f + 16.0f * (float)i;
        const int on = i == chosen, off = h->menu == 1 && (h->locked >> i & 1);
        p.sx = p.sy = 0.5f;
        p.cut = 100;
        p.add = 69;
        p.x = on ? -26.9f : -31.4f;
        p.y = y - 89.5f * p.sy;
        draw(CAMP + (on ? 132 : 134), tick, &p);
        letters(words[i], on ? -4.0f : -14.0f, y - 6.0f, 0.92f, off ? 0x38383880u : 0x80808080u);
        if (on) {
            p.sx = p.sy = 0.55f;
            p.add = 0;
            p.x = -10;
            p.y = y - 4;
            draw(CAMP + 22, tick, &p);
            p.x = 84;
            p.y = y;
            draw(CAMP + 28, tick, &p);
        }
    }
    /* Namensfeld */
    p.sx = p.sy = 0.52f;
    p.cut = 0;
    p.add = 19;
    p.x = 245.2f;
    p.y = 84;
    draw(CAMP + 93, tick, &p);
    letters("Roxas", 226, 66, 1, 0x80808080u);
    letters(L("ST", "LV"), 226, 81, 1, 0x80602080u);
    letters(L("LP", "HP"), 226, 93, 1, 0x20802080u);
    snprintf(text, sizeof(text), "%d", h->level);
    letters(text, 274 - letters_w((const u8 *)text, (int)strlen(text), 1), 81, 1, 0x80808080u);
    snprintf(text, sizeof(text), "%d", h->hp);
    letters(text, 274 - letters_w((const u8 *)text, (int)strlen(text), 1), 93, 1, 0x80808080u);
    letters(L("TAG", "DAY"), 224, 25, 1, 0x80500880u);
    digits(51, h->day, 276, 26);
    /* unten: Taler, Herzpunkte, Erklaerung */
    letters(L("TALER", "MUNNY"), -26, 160, 1, 0x80400c80u);
    digits(51, h->munny, 74, 160);
    letters(L("HERZPUNKTE", "HEARTS"), -26, 174, 0.85f, 0x18508080u);
    digits(61, h->hearts, 74, 174);
    line(h->menu == 2 ? sub_help[h->entry - 10] : help[chosen], 92, 162);
    if (h->menu == 3) {
        block(-32, 0, 288, 192, 0x00000050u);
        if (nlines > 21) middle(L("Spiel beenden und zur\xfc" "ck zum Titelbildschirm?", "Return to the title screen?"), 128, 60, 0x80808080u);
        capsules(answers, 2, h->entry, 92);
    }
}

/* --- Speichermenue --------------------------------------------------------------------------------- */

static KhLetter place[40];
static int nplace;

void kh_hud_place(int here) /* ohne Karte kein Ort */
{
    nplace = 0;
    if (!here) return;
    for (int i = 0; i < kh_letters_shown[1].n && nplace < 40; ++i) {
        const KhLetter *l = &kh_letters_shown[1].l[i];
        int twice = 0; /* Schatten und Buchstabe */
        for (int k = 0; k < nplace; ++k) twice |= place[k].glyph == l->glyph && place[k].pen == l->pen;
        if (!twice && l->x >= 96 && l->y >= 24 && l->y < 44) place[nplace++] = *l;
    }
}

/* der Ortsname in Orange, rechtsbuendig */
static void place_name(float right, float y)
{
    static const u8 order[6] = {0, 1, 2, 2, 1, 3};
    float q[8], end = 0, shift;
    int top;
    if (nplace == 0) return;
    top = place[0].y;
    for (int i = 0; i < nplace; ++i) {
        if (kh_text_quad(&place[i], place[i].x, 0, q) && q[2] > end) end = q[2];
    }
    shift = right - end;
    for (int i = 0; i < nplace; ++i) {
        if (!kh_text_quad(&place[i], place[i].x + shift, y + (float)(place[i].y - top), q) || !use(kh_text_texture(), 0, 6)) continue;
        for (int k = 0; k < 6; ++k) {
            const int a = (order[k] & 1) * 2, b = (order[k] & 2) + 1;
            verts[nverts++] = (KhVtx){q[a], q[b], 0, 1, {128, 74, 18, 128}, q[4 + a], q[4 + b]};
        }
    }
}

static void playtime(int seconds, float right, float y)
{
    const int h = seconds / 3600, m = seconds / 60 % 60;
    Pose p = plain;
    p.sx = p.sy = 0.45f;
    p.y = y;
    p.x = right - 40 * p.sx;
    draw(SAVE + 38 + m / 10, 0, &p);
    p.x += 20 * p.sx;
    draw(SAVE + 38 + m % 10, 0, &p);
    p.x -= 38 * p.sx;
    draw(SAVE + 48, 0, &p);
    digits(SAVE - CAMP + 38, h, p.x + 5 * p.sx, y);
}

static void save_screen(const KhHud *h)
{
    const char *const choice[2] = {L("Speichern", "Save"), L("Titelbildschirm", "Title Screen")}, *const answers[2] = {L("Ja", "Yes"), L("Nein", "No")};
    const char *const help[2] = {L("Den Spielstand sichern.", "Save your progress."),
                                 L("Das Spiel beenden und zum\nTitelbildschirm zur\xfc" "ckkehren.", "Quit the game and return\nto the title screen.")};
    const char *const notes[4] = {"", L("Gespeichert.", "Saved."), L("Das Speichern ist fehlgeschlagen.", "Saving failed."), L("Gel\xf6" "scht.", "Deleted.")};
    const char *const question[5] = {"", L("Zum Titelbildschirm? Nicht Gespeichertes geht verloren.", "Go to the title screen? Unsaved progress will be lost."),
                                     L("Diesen Spielstand \xfc" "berschreiben?", "Overwrite this save?"),
                                     L("Diesen Spielstand wirklich l\xf6" "schen?", "Really delete this save?"),
                                     L("Drahtlose Verbindung starten?", "Start wireless communication?")};
    const Pose frame = {9.8f, 0, 0.4615f, 0.4615f, 0, {1, 1, 1, 1}, 0, 0, 0, 0}; /* 512 x 416 mittig, der Rahmen reicht weiter */
    static const KhSaveSlot none;
    const int top = h->slot > 2; /* das Gastspiel steht unter den drei Plaetzen: die Liste rueckt einen weiter */
    const KhSaveSlot *now = h->load && h->slot > 2 ? &none : &kh_save_slots[h->load ? h->slot : 3];
    const char *const head = h->load ? L("LADEN", "LOAD") : L("SPEICHERN", "SAVE");
    const char *says;
    char text[32];
    Pose p;
    draw(SAVE + 8, 0, &frame);
    draw(SAVE + 22, 0, &frame);
    draw(SAVE + 71, 0, &frame);
    draw(SAVE + 68, 0, &frame);
    draw(SAVE + 74, 0, &frame);
    digits(SAVE - CAMP + 28, now->munny, 60, 151.5f);
    playtime(now->seconds, 60, 167.5f);
    letters(head, 44.5f - letters_w((const u8 *)head, (int)strlen(head), 0.8f) / 2, 4.5f, 0.8f, 0x80808080u);
    letters(L("TALER", "MUNNY"), -26, 151, 0.8f, 0x80501880u);
    letters(L("SPIELZEIT", "TIME"), -26, 167, 0.8f, 0x2060ff80u);
    place_name(276, 13);
    if (h->save == 1) {
        for (int pass = 0; pass < 2; ++pass) {
            for (int i = 0; i < 2; ++i) {
                if ((i == h->entry) != pass) continue;
                p = plain;
                p.sx = p.sy = 0.5f;
                p.cut = 45;
                p.add = 90;
                p.x = 83;
                p.y = 70 + 21.0f * (float)i;
                draw(SAVE + (pass ? 0 : 2), tick, &p);
                middle(choice[i], 128, p.y - 1.5f, 0x80808080u);
                if (pass) {
                    p.add = 0;
                    p.x = 82;
                    draw(SAVE + 12, tick % 89, &p);
                }
            }
        }
    } else {
        draw(SAVE + 83, 0, &frame);
        for (int i = 0; i < 3; ++i) {
            const int n = i + top;
            const KhSaveSlot *s = n > 2 ? &none : &kh_save_slots[n];
            const float y = 37.0f * (float)i;
            p = frame;
            p.y = y;
            if (n == h->slot) p.tint[0] = 2.6f, p.tint[1] = p.tint[2] = 0.4f; /* das dunkle Rot der Vorlage ist auf dem kleinen Schirm kaum zu sehen */
            draw(SAVE + (n == h->slot ? 85 : 87), 7, &p);
            p.tint[0] = p.tint[1] = p.tint[2] = 1;
            if (n == h->slot) draw(SAVE + 86, tick, &p);
            if (s->state == 1) {
                Pose f = plain;
                f.sx = f.sy = 0.34f;
                f.x = 212;
                f.y = y + 47;
                draw(FACE + 3, tick, &f);
                digits(SAVE - CAMP + 28, s->munny, 124, y + 51);
                playtime(s->seconds, 188, y + 51);
            }
        }
        for (int i = 0; i < 3; ++i) {
            const int n = i + top;
            const KhSaveSlot *s = n > 2 ? &none : &kh_save_slots[n];
            const float y = 37.0f * (float)i;
            if (n > 2) {
                letters(L("Gastspiel", "Guest"), 50, y + 37.5f, 1, 0x80808080u);
                letters(L("Ohne eigenen Spielstand mitspielen", "Join without a save of your own"), 50, y + 51.5f, 0.75f, 0x80602080u);
                continue;
            }
            snprintf(text, sizeof(text), "%d", n + 1);
            middle(text, 33.8f, y + 43, 0x80808080u);
            if (s->state == 1) {
                snprintf(text, sizeof(text), L("Tag %d", "Day %d"), s->day);
                letters(text, 50, y + 37.5f, 1, 0x80808080u);
                const char *const castle = L("Schloss", "Castle");
                letters(castle, 188 - letters_w((const u8 *)castle, (int)strlen(castle), 0.85f), y + 38.5f, 0.85f, 0x80602080u);
                letters(L("TALER", "MUNNY"), 50, y + 51.5f, 0.75f, 0x80501880u);
            } else {
                letters(s->state == 0 ? h->load ? L("Kein Spielstand", "No save data") : L("Neuen Spielstand anlegen", "Create a new save") : L("Spielstand besch\xe4" "digt", "Damaged save"), 50, y + 44, 1, 0x60606080u);
            }
        }
        p = plain;
        p.sx = p.sy = 0.5f;
        p.x = 17;
        p.y = 45 + 37.0f * (float)(h->slot - top);
        draw(SAVE + 12, tick % 89, &p);
        if (h->guest) { /* es geht weiter */
            p.turn = top ? -1.5707963f : 1.5707963f;
            p.x = 128;
            p.y = top ? 30 : 147;
            draw(SAVE + 12, tick % 89, &p);
        }
    }
    {
        const int used = kh_save_slots[h->slot].state;
        const char *const back = L("B: Zur\xfc" "ck", "B: Back"), *const erase = L("B: Zur\xfc" "ck\nX: Spielstand l\xf6" "schen", "B: Back\nX: Delete save");
        says = h->note ? notes[h->note & 3]
             : h->load && h->slot > 2 ? L("A: Beginnen   B: Zur\xfc" "ck", "A: Start   B: Back")
             : h->load ? used == 1 ? L("A: Laden   B: Zur\xfc" "ck\nX: Spielstand l\xf6" "schen", "A: Load   B: Back\nX: Delete save") : used ? erase : back
             : h->save == 1 ? help[h->entry]
             : used ? L("A: Hier speichern   B: Zur\xfc" "ck\nX: Spielstand l\xf6" "schen", "A: Save here   B: Back\nX: Delete save")
                    : L("A: Hier speichern   B: Zur\xfc" "ck", "A: Save here   B: Back");
    }
    letters(says, 82, 160, 0.95f, h->note == 2 ? 0x80302080u : 0x80808080u);
    if (h->ask) {
        block(-32, 0, 288, 192, 0x00000068u);
        middle(question[h->ask], 128, 62, 0x80808080u);
        capsules(answers, 2, h->entry, 92);
    }
}

static int back_verts;

/* in Reihenfolge aufrufen: hinter dem 3D, dann davor; beide teilen sich die Ecken eines Bildes */
static void flush(int from)
{
    if (nverts > from) {
        GSPGPU_FlushDataCache(verts + from, (u32)(nverts - from) * sizeof(KhVtx));
        for (int n = 0; n < nbatch; ++n) {
            const int end = n + 1 < nbatch ? batch[n + 1].first : nverts;
            kh_gpu_triangles(batch[n].tex, batch[n].blend, verts, batch[n].first, end - batch[n].first);
        }
    }
    nbatch = 0;
}

void kh_hud_back(const KhHud *h)
{
    nverts = nbatch = 0;
    if (loaded == 1 && h->menu) {
        Pose p = plain;
        block(-32, 0, 288, 192, 0x02040e80u);
        draw(CAMP + 13, tick, &whole);
        draw(CAMP + 40, tick, &border);
        p.sx = p.sy = 0.568f;
        p.cut = 300;
        p.add = -76;
        p.x = 32.5f;
        p.y = -29.6f;
        draw(CAMP + 47, tick, &p);
        flush(0);
    }
    back_verts = nverts;
}

/* Eigene Ecken am Ende des Speichers: der untere Schirm wird auch ohne den oberen gezeichnet. */
int kh_fps_hide; /* im Titelbild stehen dort Woerter des Spiels */

void kh_hud_fps(void)
{
    const int keep = nverts, from = VERTS - 200;
    char text[24];
    if (!kh_show_fps || kh_fps_hide || loaded != 1 || nverts > from) return;
    nverts = from;
    nbatch = 0;
    snprintf(text, sizeof(text), "FPS %d  3D %d", kh_fps, kh_fps_3d);
    block(253 - letters_w((const u8 *)text, (int)strlen(text), 0.75f) - 3, 2, 254, 13, 0x00000060u);
    letters(text, 252 - letters_w((const u8 *)text, (int)strlen(text), 0.75f), 2.5f, 0.75f, kh_fps >= 55 ? 0x40804080u : kh_fps >= 40 ? 0x80802080u : 0x80302080u);
    flush(from);
    nverts = keep;
}

void kh_hud_draw(const KhHud *h, const uint16_t *text, int fresh)
{
    extern int kh2_prompt_kind(void);
    const float left = kh_video.wide ? -30.0f : 2.0f, right = kh_video.wide ? 286.0f : 254.0f;
    const int kind = h->menu || h->over || (h->deck && h->mode == 9) ? -1 : kh2_prompt_kind();
    if (loaded != 1) return;
    if (h->save) {
        save_screen(h);
        flush(back_verts);
        return;
    }
    if (h->menu) menu_front(h);
    if (h->over) {
        const char *const on = L("Fortsetzen", "Continue"), *const quit = L("R\xfc" "ckzug", "Retreat");
        const char *const over[3] = {on, quit, ""};
        const char *const easier[3] = {on, L("Vereinfachen", "Make it easier"), quit};
        const char *const answers[2] = {L("Ja", "Yes"), L("Nein", "No")};
        const char *const scene[2] = {on, L("Szene \xfc" "berspringen", "Skip Scene")};
        if (h->prompt == 2) middle(L("Bist du sicher?", "Are you sure?"), 128, 98, 0x80808080u);
        const char *const title[5] = {"Pause", L("Speicherpunkt", "Save Point"), L("Gespeichert", "Saved"), L("Fehler", "Error"), L("Kein Platz frei", "No free slot")};
        const char *const saving[2] = {L("Speichern", "Save"), L("Nicht speichern", "Don't save")}, *const fine[1] = {L("Weiter", "OK")};
        if (h->prompt >= 3) pause_band(title[h->prompt - 3], 128, 58);
        if (h->prompt == 6) middle(L("Der Spielstand wurde nicht geschrieben.", "The save was not written."), 128, 74, 0x80808080u);
        if (h->prompt == 7) middle(L("Bitte im Schloss speichern.", "Please save at the castle."), 128, 74, 0x80808080u);
        capsules(h->prompt >= 5 ? fine : h->prompt == 4 ? saving : h->prompt == 3 ? scene : h->prompt == 2 ? answers : h->prompt ? easier : over,
                 h->over, h->entry, h->prompt >= 3 ? 88 : 120);
    }
    static int held;
    if (held && !h->hold) fresh = 1;
    held = h->hold;
    if (h->hold) fresh = 0;
    if (h->deck && fresh) { /* solange ein Infotext laeuft, nimmt Days die Woerter weg: dann bleiben die letzten stehen */
        u32 any = 0;
        for (u32 i = 0; i < KH_LABEL_W * KH_LABEL_H; ++i) any += text[i] & 1;
        int n = 0;
        for (int i = 0; i < kh_letters_shown[0].n; ++i) n += kh_letters_shown[0].l[i].label;
#ifdef KH_NO_WORDS
        any = n = 0;
#endif
        fresh = any > 20 || n > 0;
        label_seen |= any > 20;
        if (fresh) {
            nwords = 0;
            for (int i = 0; i < kh_letters_shown[0].n && nwords < 64; ++i) {
                if (kh_letters_shown[0].l[i].label) words[nwords++] = kh_letters_shown[0].l[i];
            }
        }
    }
    if (h->deck && fresh) {
        u16 *t = label_tex.data;
        for (u32 y = 0; y < KH_LABEL_H; ++y) {
            for (u32 x = 0; x < KH_LABEL_W; ++x) {
                t[(y & ~7u) * 128 + (x & ~7u) * 8 + morton(x & 7, y & 7)] = text[y * KH_LABEL_W + x];
            }
        }
        C3D_TexFlush(&label_tex);
    }
    heal_light();
    if (h->gauge) gauge(h, right);
    if (h->deck) deck(h, left);
    if (kind >= 0) reaction(kind, left, h->deck == 80 ? 70.0f : 117.0f);
    flush(back_verts);
}
