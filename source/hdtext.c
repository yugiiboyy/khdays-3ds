#include <3ds.h>
#include <citro3d.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gpu.h"
#include "hdtext.h"
#include "kh3ds.h"

#define FILE_NAME "sdmc:/3ds/khdays/kh2/text.bin"
#define CANVASES 96
#define OPS 3072
#define NONE 0xffffu
#define PLACES 48

typedef struct Op {
    s16 x, y;
    u16 glyph, next;
    u8 cl, under, w, h;
    s8 left, step;
    u8 bits[13];
} Op;
typedef struct Area {
    const u8 *base, *vram;
    u32 bytes, used;
    int w, h, row;
    u16 first, last;
} Area;
typedef struct Place {
    const Area *area;
    const u16 *palette;
    int layer, x, y, x0, y0, x1, y1;
    const u8 *vram;
    int row;
} Place;
typedef struct Glyph {
    u16 code;
    s8 left, top;
    u8 w, h, u, v, step;
} Glyph;

/* wie im DS-Programm (NNS g2d) */
typedef struct Canvas { u8 *chars; int w, h; u8 bpp, pad[3]; int row; } Canvas;
typedef struct Image { const s8 *widths; const u8 *bits; } Image;

int kh_hd_text = 1;
KhLetters kh_letters[2], kh_letters_shown[2];

void kh_text_show(int engine)
{
    const int n = kh_letters[engine].n;
    kh_letters_shown[engine].n = n;
    memcpy(kh_letters_shown[engine].l, kh_letters[engine].l, (size_t)n * sizeof(KhLetter));
}
uint16_t kh_letter_at[192][256];
uint8_t kh_letter_row[192];
static Op ops[OPS];
static Area areas[CANVASES];
static u16 spare = NONE;
static const u8 *low = (const u8 *)~0u, *high;
static u32 clock_;
static LightLock lock;
static int ready;
static Glyph glyphs[512];
static int first_of[2], count_of[2];
static C3D_Tex atlas;
static KhVtx *verts;
static u16 pending;
static Place places[PLACES];
static int nplaces;

static u32 morton(u32 x, u32 y)
{
    return (x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3;
}

static void load(void)
{
    u8 *data, *t;
    u32 size, at = 4, n = 0, x = 1, y = 1, row = 0;
    FILE *f = fopen(FILE_NAME, "rb");
    ready = -1;
    if (f == NULL) return;
    fseek(f, 0, SEEK_END);
    size = (u32)ftell(f);
    fseek(f, 0, SEEK_SET);
    data = malloc(size);
    if (data == NULL || fread(data, 1, size, f) != size || memcmp(data, "KHT1", 4) != 0 || !C3D_TexInit(&atlas, 256, 256, GPU_LA4)) {
        fclose(f);
        free(data);
        return;
    }
    fclose(f);
    verts = linearAlloc(2 * KH_LETTERS * 6 * sizeof(KhVtx));
    t = atlas.data;
    memset(t, 0xf0, 256 * 256);
    const u8 *heads[2];
    for (int s = 0; s < 2; ++s) {
        memcpy(&count_of[s], data + at, 4);
        heads[s] = data + at + 4;
        at += 4 + 12 * (u32)count_of[s];
    }
    if (count_of[0] + count_of[1] > 512 || verts == NULL) {
        free(data);
        return;
    }
    for (int s = 0; s < 2; ++s) {
        first_of[s] = (int)n;
        for (int i = 0; i < count_of[s]; ++i, ++n) {
            const u8 *h = heads[s] + 12 * i;
            Glyph *g = &glyphs[n];
            u32 from;
            memcpy(&g->code, h, 2);
            memcpy(&from, h + 8, 4);
            g->left = (s8)h[2];
            g->top = (s8)h[3];
            g->w = h[4];
            g->h = h[5];
            g->step = h[6];
            if (x + g->w + 1 > 256) {
                x = 1;
                y += row + 1;
                row = 0;
            }
            if (y + g->h + 1 > 256) {
                free(data);
                return;
            }
            for (u32 b = 0; b < g->h; ++b) {
                for (u32 a = 0; a < g->w; ++a) {
                    const u32 px = x + a, py = y + b;
                    t[(py & ~7u) * 256 + (px & ~7u) * 8 + morton(px & 7, py & 7)] = 0xf0 | data[at + from + b * g->w + a];
                }
            }
            g->u = (u8)x;
            g->v = (u8)y;
            x += g->w + 1u;
            if (g->h > row) row = g->h;
        }
    }
    free(data);
    C3D_TexSetFilter(&atlas, GPU_NEAREST, GPU_NEAREST);
    C3D_TexFlush(&atlas);
    for (int i = 0; i < OPS; ++i) ops[i].next = i + 1 < OPS ? (u16)(i + 1) : NONE;
    spare = 0;
    LightLock_Init(&lock);
    ready = 1;
    kh_log("HD-Text: %d Zeichen aus KH2", (int)n);
}

static int glyph_of(int size, u32 code)
{
    int a = first_of[size], b = a + count_of[size];
    while (a < b) {
        const int m = (a + b) / 2;
        if (glyphs[m].code == code) return m;
        if (glyphs[m].code < code) a = m + 1;
        else b = m;
    }
    return -1;
}

/* --- Spielkern: was gezeichnet wird --- */

static void forget(Area *a)
{
    if (a->first != NONE) {
        ops[a->last].next = spare;
        spare = a->first;
    }
    a->first = a->last = NONE;
}

static void drop_ops(Area *a, int cl, int x0, int y0, int x1, int y1)
{
    u16 before = NONE;
    for (u16 i = a->first; i != NONE;) {
        const u16 next = ops[i].next;
        if ((cl < 0 || ops[i].cl == cl) && ops[i].x >= x0 && ops[i].x < x1 && ops[i].y >= y0 && ops[i].y < y1) {
            if (before == NONE) a->first = next;
            else ops[before].next = next;
            if (a->last == i) a->last = before;
            ops[i].next = spare;
            spare = i;
        } else {
            before = i;
        }
        i = next;
    }
}

/* Der Arbeitsspeicher gehoert jemand anderem; was im Videospeicher steht, gilt weiter. */
static void detach(Area *a)
{
    if (a->vram != NULL && a->vram != a->base && a->first != NONE) {
        for (int i = 0; i < CANVASES; ++i) {
            Area *b = &areas[i];
            if (b != a && b->bytes != 0 && b->base == NULL && b->vram < a->vram + a->bytes && a->vram < b->vram + b->bytes) {
                forget(b);
                b->bytes = b->used = 0;
            }
        }
        a->base = NULL;
        return;
    }
    forget(a);
    a->bytes = a->used = 0;
}

static Area *area_of(const Canvas *c)
{
    Area *best = &areas[0];
    const u32 bytes = (u32)(c->row * c->h) * 32u;
    for (int i = 0; i < CANVASES; ++i) {
        Area *a = &areas[i];
        if (a->bytes != 0 && a->base == c->chars && a->bytes == bytes && a->row == c->row) {
            a->used = ++clock_;
            return a;
        }
    }
    for (int i = 0; i < CANVASES; ++i) {
        Area *a = &areas[i];
        if (a->bytes != 0 && a->base != NULL && a->base < c->chars + bytes && c->chars < a->base + a->bytes) { /* der Speicher ist neu vergeben */
            detach(a);
        }
        if (a->used < best->used) best = a;
    }
    if (best->bytes != 0) forget(best);
    best->base = c->chars;
    best->bytes = bytes;
    best->w = c->w;
    best->h = c->h;
    best->row = c->row;
    best->first = best->last = NONE;
    best->used = ++clock_;
    best->vram = (u32)c->chars >> 24 == 0x0e ? c->chars : NULL;
    if (c->chars < low) low = c->chars;
    if (c->chars + bytes > high) high = c->chars + bytes;
    return best;
}

static inline int pixel(const u8 *base, int row, int x, int y)
{
    const u8 b = base[((y >> 3) * row + (x >> 3)) * 32 + (y & 7) * 4 + (x & 7) / 2];
    return (x & 1) ? b >> 4 : b & 15;
}

int khdays_ui_text_layout_glyph(const void *o, const void *f, double x, double y, unsigned ch)
{
    (void)o; (void)f; (void)x; (void)y;
    pending = (u16)ch;
    return 0;
}

extern void __real_DrawGlyphLine(const Canvas *c, const u8 *const *const *font, int x, int y, int cl, const Image *image);
void __wrap_DrawGlyphLine(const Canvas *c, const u8 *const *const *font, int x, int y, int cl, const Image *image);
void __wrap_DrawGlyphLine(const Canvas *c, const u8 *const *const *font, int x, int y, int cl, const Image *image)
{
    const u8 *sheet = (*font)[2]; /* pRes->pGlyph: Breite, Hoehe, Groesse, -, Punkttiefe */
    const int w = sheet[0], h = sheet[1], ink = (u8)image->widths[1];
    const u16 code = pending;
    int glyph = -1;
    pending = 0;
    if (ready == 0 && kh_hd_text) load();
    if (kh_hd_text && ready == 1 && c->bpp == 4 && code > 32 && (h == 8 || h == 10) && w <= 10 && ink <= w && cl > 0 && cl < 16 && c->row > 0 && c->h > 0) {
        glyph = glyph_of(h == 10, code);
    }
    if (glyph >= 0) {
        Op op;
        int votes[16] = {0}, under = 0;
        memset(&op, 0, sizeof(op));
        for (int b = 0; b < h; ++b) {
            for (int a = 0; a < w; ++a) {
                const int from = b * w + a, to = b * ink + a, px = x + a, py = y + b;
                if (a < ink && (image->bits[from >> 3] >> (7 - (from & 7)) & 1)) op.bits[to >> 3] |= (u8)(1 << (to & 7));
                if (px >= 0 && py >= 0 && px < 8 * c->w && py < 8 * c->h) ++votes[pixel(c->chars, c->row, px, py)];
            }
        }
        for (int i = 1; i < 16; ++i) {
            if (votes[i] > votes[under]) under = i;
        }
        op.left = image->widths[0];
        op.step = image->widths[2];
        op.x = (s16)(x - op.left);
        op.y = (s16)y;
        op.glyph = (u16)glyph;
        op.cl = (u8)cl;
        op.under = (u8)under;
        op.w = (u8)ink;
        op.h = (u8)h;
        LightLock_Lock(&lock);
        Area *a = area_of(c);
        drop_ops(a, cl, op.x - 1, y - 2, op.x + 2, y + 3);
        if (spare == NONE) { /* die aelteste Flaeche hergeben */
            Area *old = NULL;
            for (int i = 0; i < CANVASES; ++i) {
                if (&areas[i] != a && areas[i].bytes != 0 && areas[i].first != NONE && (old == NULL || areas[i].used < old->used)) old = &areas[i];
            }
            forget(old != NULL ? old : a);
        }
        const u16 n = spare;
        spare = ops[n].next;
        op.next = NONE;
        ops[n] = op;
        if (a->first == NONE) a->first = n;
        else ops[a->last].next = n;
        a->last = n;
        LightLock_Unlock(&lock);
    }
    __real_DrawGlyphLine(c, font, x, y, cl, image);
}

extern void __real_ClearAreaLine(const Canvas *c, int cl, int x, int y, int w, int h);
void __wrap_ClearAreaLine(const Canvas *c, int cl, int x, int y, int w, int h);
void __wrap_ClearAreaLine(const Canvas *c, int cl, int x, int y, int w, int h)
{
    __real_ClearAreaLine(c, cl, x, y, w, h);
    if (ready != 1 || c->bpp != 4 || c->row <= 0 || c->h <= 0) return;
    LightLock_Lock(&lock);
    drop_ops(area_of(c), -1, x - 3, y - 4, x + w - 3, y + h - 4);
    LightLock_Unlock(&lock);
}

/* Andere Bilder liegen jetzt dort, wo Text stand: ohne das bliebe er als Geisterschrift darueber stehen. */
static void covered(const u8 *to, u32 n, const u8 *from)
{
    for (int i = 0; i < CANVASES; ++i) {
        Area *a = &areas[i];
        const u8 *x, *y;
        if (a->bytes == 0 || a->vram == NULL || a->vram == a->base || a->vram >= to + n || to >= a->vram + a->bytes) continue;
        if (from != NULL && a->base != NULL && from < a->base + a->bytes && a->base < from + n) continue; /* ihr eigener Text */
        x = to > a->vram ? to : a->vram;
        y = to + n < a->vram + a->bytes ? to + n : a->vram + a->bytes;
        if ((u32)(y - x) * 2 < a->bytes) continue; /* nur ein Stueck: das merkt place() */
        a->vram = NULL;
        if (a->base == NULL) {
            forget(a);
            a->bytes = a->used = 0;
        }
    }
}

/* Nach jeder Kopie des Spiels: kommt eine Textflaeche in den Videospeicher? */
void khdays_ui_text_memory_copy(const void *s, void *d, u32 n, u32 o)
{
    const u8 *from = s, *to = d;
    (void)o;
    if (ready != 1 || n < 32 || (u32)to >> 24 != 0x0e) return;
    LightLock_Lock(&lock);
    covered(to, n, from);
    if (from >= high || from + n <= low) {
        LightLock_Unlock(&lock);
        return;
    }
    for (int i = 0; i < CANVASES; ++i) {
        Area *a = &areas[i];
        if (a->bytes == 0 || a->base == NULL || from >= a->base + a->bytes || a->base >= from + n) continue;
        a->vram = to + (a->base - from);
        for (int k = 0; k < CANVASES; ++k) { /* was vorher dort stand */
            Area *b = &areas[k];
            if (b->bytes != 0 && b->base == NULL && b->vram < a->vram + a->bytes && a->vram < b->vram + b->bytes) {
                forget(b);
                b->bytes = b->used = 0;
            }
        }
    }
    LightLock_Unlock(&lock);
}

void khdays_ui_text_memory_clear(const void *d, u32 n)
{
    const u8 *to = d;
    if (ready != 1 || n < 32 || ((u32)to >> 24 != 0x0e && (to >= high || to + n <= low))) return;
    LightLock_Lock(&lock);
    if ((u32)to >> 24 == 0x0e) covered(to, n, NULL);
    for (int i = 0; i < CANVASES; ++i) {
        Area *a = &areas[i];
        if (a->bytes != 0 && a->base != NULL && to <= a->base && a->base + a->bytes <= to + n) detach(a);
    }
    LightLock_Unlock(&lock);
}

/* --- 2D-Kern: was davon zu sehen ist --- */

void kh_text_begin(int engine)
{
    kh_letters[engine].n = 0;
    nplaces = 0;
    for (int y = 0; y < 192; ++y) {
        if (kh_letter_row[y]) memset(kh_letter_at[y], 0, sizeof(kh_letter_at[y]));
    }
    memset(kh_letter_row, 0, sizeof(kh_letter_row));
}

void kh_text_tile(int layer, const uint8_t *tile, int x, int y, const uint16_t *palette)
{
    static const Area *last;
    const Area *a = last;
    const u8 *vram = a != NULL ? *(const u8 *const volatile *)&a->vram : NULL; /* das Spiel kann sie jederzeit aendern */
    u32 n;
    int row;
    if (ready != 1) return;
    if (a == NULL || a->bytes == 0 || vram == NULL || tile < vram || tile >= vram + a->bytes) {
        u32 newest = 0;
        a = NULL;
        for (int i = 0; i < CANVASES; ++i) {
            const Area *b = &areas[i];
            if (b->bytes != 0 && b->first != NONE && b->vram != NULL && tile >= b->vram && tile < b->vram + b->bytes && b->used > newest) {
                a = b;
                newest = b->used;
            }
        }
        if (a == NULL) return;
        last = a;
        vram = *(const u8 *const volatile *)&a->vram;
        if (vram == NULL || tile < vram) return;
    }
    n = (u32)(tile - vram);
    row = *(const volatile __typeof__(a->row) *)&a->row;
    if ((n & 31) || row <= 0) return;
    n /= 32;
    const int ox = x - 8 * (int)(n % (u32)row), oy = y - 8 * (int)(n / (u32)row);
    for (int i = nplaces - 1; i >= -1; --i) {
        Place *p;
        if (i < 0) {
            if (nplaces == PLACES) return;
            p = &places[nplaces++];
            *p = (Place){a, palette, layer, ox, oy, x, y, x + 8, y + 8, vram, row};
            return;
        }
        p = &places[i];
        if (p->area == a && p->layer == layer && p->x == ox && p->y == oy && p->palette == palette) {
            if (x < p->x0) p->x0 = x;
            if (y < p->y0) p->y0 = y;
            if (x + 8 > p->x1) p->x1 = x + 8;
            if (y + 8 > p->y1) p->y1 = y + 8;
            return;
        }
    }
}

static const Op *before; /* der Buchstabe davor in derselben Zeile, wenn auch er ersetzt ist */

static void place(KhLetters *out, const Place *p, const Op *o, int deck)
{
    const Area *a = p->area;
    int ink = 0, same = 0, gone = 0, blank = 0, flood = 0;
    KhLetter *l;
    for (int pass = 0; pass < 2; ++pass) {
        for (int b = 0; b < o->h; ++b) {
            const int cy = o->y + b, sy = p->y + cy;
            if (cy < 0 || cy >= 8 * a->h || sy < p->y0 || sy >= p->y1 || sy < 0 || sy >= 192) continue;
            for (int i = 0; i < o->w; ++i) {
                const int n = b * o->w + i, cx = o->x + o->left + i, sx = p->x + cx;
                int v;
                if (!(o->bits[n >> 3] >> (n & 7) & 1)) { /* rundherum dieselbe Farbe: eine Flaeche, kein Buchstabe */
                    if (pass == 0 && cx >= 0 && cx < 8 * a->w && sx >= p->x0 && sx < p->x1) {
                        ++blank;
                        flood += pixel(a->vram, a->row, cx, cy) == o->cl;
                    }
                    continue;
                }
                if (cx < 0 || cx >= 8 * a->w || sx < p->x0 || sx >= p->x1 || sx < 0 || sx >= 256) continue;
                v = pixel(a->vram, a->row, cx, cy);
                if (pass == 0) {
                    ++ink;
                    same += v == o->cl;
                    gone += v == o->under && v != o->cl;
                } else if (v == o->cl) {
                    kh_letter_at[sy][sx] = (u16)(out->n + 1);
                    kh_letter_row[sy] = 1;
                    ++out->l[out->n].total;
                }
            }
        }
        if (pass == 0) {
            if (ink == 0 || gone != 0 || (blank > 3 && flood * 2 > blank) || same * 5 < ink || out->n == KH_LETTERS) {
                before = NULL;
                return;
            }
            l = &out->l[out->n];
            memset(l, 0, sizeof(*l));
            l->x = (s16)(p->x + o->x);
            l->y = (s16)(p->y + o->y);
            l->glyph = o->glyph;
            if (before != NULL && before->cl == o->cl && before->y == o->y && o->x >= before->x + before->step && o->x <= before->x + before->step + 6) { /* auch ueber ein Leerzeichen */
                l->x = l[-1].x;
                l->pen = (s16)(l[-1].pen + glyphs[before->glyph].step + (o->x - before->x - before->step) * 20);
            }
            l->layer = (u8)p->layer;
            l->label = deck != 0 && p->layer == 1 && l->y + 4 >= deck && l->x < 96;
            l->colour = p->palette[o->cl] | 0x8000u;
            l->under = o->under ? p->palette[o->under] | 0x8000u : 0;
        }
    }
    ++out->n;
    before = o;
}

void kh_text_place(int engine, int deck)
{
    if (nplaces == 0) return;
    LightLock_Lock(&lock);
    for (int i = 0; i < nplaces; ++i) {
        const Place *p = &places[i];
        if (p->area->bytes == 0 || p->area->vram == NULL || p->area->vram != p->vram || p->area->row != p->row) continue;
        before = NULL;
        areas[p->area - areas].used = ++clock_; /* zu sehen: nicht verdraengen */
        for (u16 n = p->area->first; n != NONE; n = ops[n].next) place(&kh_letters[engine], p, &ops[n], deck);
    }
    LightLock_Unlock(&lock);
}

/* --- Grafikkern --- */

void *kh_text_texture(void) { return &atlas; }

int kh_text_quad(const KhLetter *l, float x, float y, float out[8])
{
    const Glyph *g = &glyphs[l->glyph];
    const float px = (float)(int)(x * 1.25f + 100.5f + (float)(l->pen + g->left) / 16) - 100.0f, py = (float)(int)(y * 1.25f + 100.5f) - 100.0f + (float)g->top;
    if (l->rgba[3] == 0) return 0;
    out[0] = px * 0.8f;
    out[1] = py * 0.8f;
    out[2] = (px + (float)g->w) * 0.8f;
    out[3] = (py + (float)g->h) * 0.8f;
    out[4] = (float)g->u / 256;
    out[5] = 1 - (float)g->v / 256;
    out[6] = (float)(g->u + g->w) / 256;
    out[7] = 1 - (float)(g->v + g->h) / 256;
    return 1;
}

void kh_text_draw(int engine)
{
    static const u8 order[6] = {0, 1, 2, 2, 1, 3};
    KhVtx *const v = verts + engine * KH_LETTERS * 6;
    int n = 0;
    if (ready != 1) return;
    for (int i = 0; i < kh_letters_shown[engine].n; ++i) {
        const KhLetter *l = &kh_letters_shown[engine].l[i];
        float q[8];
        if (l->label || l->seen * 2 < l->total || !kh_text_quad(l, l->x, l->y, q)) continue;
        for (int k = 0; k < 6; ++k, ++n) {
            const int a = (order[k] & 1) * 2, b = (order[k] & 2) + 1;
            v[n] = (KhVtx){q[a], q[b], 0, 1, {l->rgba[0], l->rgba[1], l->rgba[2], l->rgba[3]}, q[4 + a], q[4 + b]};
        }
    }
    if (n == 0) return;
    GSPGPU_FlushDataCache(v, (u32)n * sizeof(KhVtx));
    kh_gpu_triangles(&atlas, 0, v, 0, n);
}
