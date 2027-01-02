/* Die 2D-Werke des DS, zeilen- und kachelweise (fast2d.h). Verhalten nach GBATEK und wie der Referenz-Zeichner
 * build/port/gpu/gpu2d.c; display.c kann beide im Testbetrieb vergleichen. */
#include "fast2d.h"
#include "hdtext.h"
#include "hud.h"
#include "kh3ds.h"
#include <string.h>

#define W KHDAYS_SCREEN_W
#define H KHDAYS_SCREEN_H
#define OPAQUE 0x8000u
#define PAGE KHDAYS_VRAM_PAGE
#define THREED 0x7fffu /* Platzhalterfarbe des 3D in der Ebene BG0 */

#include <3ds/types.h>

typedef struct Eng {
    const KhdaysGpuInput *in;
    int id;
    const u8 *io, *oam;
    const u16 *bg_pal, *obj_pal;
    int bg, obj, bg_ext, obj_ext;
    u32 dispcnt, char_base, screen_base;
} Eng;

typedef struct Obj {
    int16_t x, y, w, h, bw, bh;
    int16_t pa, pb, pc, pd;
    u16 a0, a1, a2;
    u8 affine, mode, prio, index;
} Obj;

static const u8 zero_page[PAGE] __attribute__((aligned(4)));
static u16 layer[4][W + 16] __attribute__((aligned(4)));
const uint16_t *kh_2d_objects_only;
static u16 obj_color[W];
static u8 obj_attr[W]; /* Prioritaet, Bit 2: mischt immer (halbdurchsichtig oder Bitmap) */
static u8 obj_window[W], mask[W];
static u32 top[W], second[W], below[W], below2[W];
static Obj objs[128];
static int nobjs;

static inline u16 rd16(const u8 *p) { return *(const u16 *)p; }
static inline u32 rd32(const u8 *p) { return *(const u32 *)p; }

static inline const u8 *at(const Eng *e, int area, u32 address)
{
    const u8 *page;
    address &= khdays_vram_area_size[area] - 1;
    page = e->in->vram->page[area][address / PAGE];
    return (page != NULL ? page : zero_page) + address % PAGE;
}

/* --- Hintergruende --- */

static int ext_slot(const Eng *e, int bg, u16 cnt)
{
    if (!(e->dispcnt & (1u << 30))) {
        return -1;
    }
    return bg < 2 && (cnt & 0x2000) ? bg + 2 : bg;
}

static int text_bg(const Eng *e, int bg, int line, u16 *restrict out)
{
    const u16 cnt = rd16(e->io + 0x08 + 2 * bg);
    const u32 hofs = rd16(e->io + 0x10 + 4 * bg) & 0x1ff, vofs = rd16(e->io + 0x12 + 4 * bg) & 0x1ff;
    const unsigned size = cnt >> 14;
    const u32 wmask = (size & 1) ? 63 : 31, y = ((u32)line + vofs) & ((size & 2) ? 511 : 255);
    const u32 screen = e->screen_base + ((cnt >> 8) & 31) * 0x800u + (y >> 8) * ((size & 1) ? 2u : 1u) * 0x800u +
                       ((y >> 3) & 31) * 64u;
    const u32 chars = e->char_base + ((cnt >> 2) & 15) * 0x4000u;
    const int slot = (cnt & 0x80) ? ext_slot(e, bg, cnt) : -1;
    const u16 *map[2];
    u16 *dst = out - (hofs & 7);
    u32 column = hofs >> 3;
    int any = 0;
    map[0] = (const u16 *)at(e, e->bg, screen);
    map[1] = (size & 1) ? (const u16 *)at(e, e->bg, screen + 0x800u) : map[0];
    for (int n = 0; n < 33; ++n, ++column, dst += 8) {
        const u32 c = column & wmask;
        const u16 entry = map[c >> 5][c & 31];
        const u32 py = (entry & 0x800) ? 7 - (y & 7) : (y & 7);
        if (cnt & 0x80) {
            const u32 *row = (const u32 *)at(e, e->bg, chars + (entry & 0x3ff) * 64u + py * 8u);
            const u8 *p = (const u8 *)row;
            const u16 *pal;
            if ((row[0] | row[1]) == 0) {
                continue;
            }
            any = 1;
            pal = slot >= 0 ? (const u16 *)at(e, e->bg_ext, (u32)slot * 0x2000u + (entry >> 12) * 512u) : e->bg_pal;
            if (entry & 0x400) {
                for (int x = 0; x < 8; ++x) {
                    if (p[7 - x]) dst[x] = pal[p[7 - x]] | OPAQUE;
                }
            } else {
                for (int x = 0; x < 8; ++x) {
                    if (p[x]) dst[x] = pal[p[x]] | OPAQUE;
                }
            }
        } else {
            u32 bits = *(const u32 *)at(e, e->bg, chars + (entry & 0x3ff) * 32u + py * 4u);
            const u16 *pal = e->bg_pal + (entry >> 12) * 16u;
            if (bits == 0) {
                continue;
            }
            any = 1;
            if (entry & 0x400) {
                for (int x = 7; x >= 0; --x, bits >>= 4) {
                    if (bits & 15) dst[x] = pal[bits & 15] | OPAQUE;
                }
            } else {
                for (int x = 0; x < 8; ++x, bits >>= 4) {
                    if (bits & 15) dst[x] = pal[bits & 15] | OPAQUE;
                }
            }
        }
    }
    return any;
}

enum { AFFINE, AFFINE_EXT, BITMAP256, BITMAP_DIRECT, LARGE_BITMAP, TEXT_BG };

static int affine_bg(const Eng *e, int bg, int kind, int32_t refx, int32_t refy, u16 *restrict out)
{
    static const u16 bitmap_w[4] = {128, 256, 512, 512}, bitmap_h[4] = {128, 256, 256, 512};
    const u16 cnt = rd16(e->io + 0x08 + 2 * bg);
    const u8 *regs = e->io + 0x20 + 0x10 * (bg - 2);
    const int32_t pa = (int16_t)rd16(regs), pc = (int16_t)rd16(regs + 4);
    const unsigned size = cnt >> 14;
    const int wrap = (cnt & 0x2000) != 0;
    const u32 chars = e->char_base + ((cnt >> 2) & 15) * 0x4000u;
    const u32 screen = e->screen_base + ((cnt >> 8) & 31) * 0x800u;
    const u32 bitmap = kind == LARGE_BITMAP ? 0 : ((cnt >> 8) & 31) * 0x4000u;
    const int slot = kind == AFFINE_EXT ? ext_slot(e, bg, cnt) : -1;
    int32_t w, h, x0 = 0, x1 = W;
    if (kind == AFFINE || kind == AFFINE_EXT) {
        w = h = 128 << size;
    } else if (kind == LARGE_BITMAP) {
        w = (size & 1) ? 1024 : 512;
        h = (size & 1) ? 512 : 1024;
    } else {
        w = bitmap_w[size];
        h = bitmap_h[size];
    }
    if (pa == 256 && pc == 0) { /* ungedreht: ganze Zeile */
        int32_t py = refy >> 8, px = refx >> 8;
        if (wrap) {
            py &= h - 1;
        } else {
            if (py < 0 || py >= h) {
                return 0;
            }
            x0 = px < 0 ? -px : 0;
            x1 = w - px < W ? w - px : W;
        }
        if (kind == BITMAP_DIRECT || kind == BITMAP256 || kind == LARGE_BITMAP) {
            const u32 bytes = kind == BITMAP_DIRECT ? 2 : 1;
            for (int x = x0; x < x1;) {
                const int32_t sx = wrap ? (px + x) & (w - 1) : px + x;
                const u32 address = bitmap + (u32)(py * w + sx) * bytes;
                const u8 *p = at(e, e->bg, address);
                int run = w - sx;
                const int page = (int)((PAGE - (address & (PAGE - 1))) / bytes);
                run = run > page ? page : run;
                run = run > x1 - x ? x1 - x : run;
                if (kind == BITMAP_DIRECT) {
                    for (int i = 0; i < run; ++i) {
                        const u16 c = ((const u16 *)p)[i];
                        out[x + i] = (c & OPAQUE) ? c : 0;
                    }
                } else {
                    for (int i = 0; i < run; ++i) {
                        if (p[i]) out[x + i] = e->bg_pal[p[i]] | OPAQUE;
                    }
                }
                x += run;
            }
            return x1 > x0;
        }
    }
    for (int x = x0; x < x1; ++x) {
        int32_t px = (refx + pa * x) >> 8, py = (refy + pc * x) >> 8;
        if (wrap) {
            px &= w - 1;
            py &= h - 1;
        } else if (px < 0 || px >= w || py < 0 || py >= h) {
            continue;
        }
        switch (kind) {
        case AFFINE: {
            const u8 tile = *at(e, e->bg, screen + (u32)((py >> 3) * (w >> 3) + (px >> 3)));
            const u8 index = *at(e, e->bg, chars + tile * 64u + (u32)((py & 7) * 8 + (px & 7)));
            if (index) out[x] = e->bg_pal[index] | OPAQUE;
            break;
        }
        case AFFINE_EXT: {
            const u16 entry = rd16(at(e, e->bg, screen + (u32)((py >> 3) * (w >> 3) + (px >> 3)) * 2u));
            const u32 tx = (entry & 0x400) ? 7 - (px & 7) : (px & 7), ty = (entry & 0x800) ? 7 - (py & 7) : (py & 7);
            const u8 index = *at(e, e->bg, chars + (entry & 0x3ffu) * 64u + ty * 8u + tx);
            if (index) {
                out[x] = (slot >= 0 ? rd16(at(e, e->bg_ext, (u32)slot * 0x2000u + (entry >> 12) * 512u + index * 2u))
                                    : e->bg_pal[index]) | OPAQUE;
            }
            break;
        }
        case BITMAP_DIRECT: {
            const u16 c = rd16(at(e, e->bg, bitmap + (u32)(py * w + px) * 2u));
            if (c & OPAQUE) out[x] = c;
            break;
        }
        default: {
            const u8 index = *at(e, e->bg, bitmap + (u32)(py * w + px));
            if (index) out[x] = e->bg_pal[index] | OPAQUE;
            break;
        }
        }
    }
    return 1;
}

static int bg_kind(const Eng *e, int bg)
{
    static const signed char table[8][4] = {{0, 0, 0, 0}, {0, 0, 0, 1}, {0, 0, 1, 1},  {0, 0, 0, 2},
                                            {0, 0, 1, 2}, {0, 0, 2, 2}, {0, -1, 3, -1}, {-1, -1, -1, -1}};
    const unsigned mode = e->dispcnt & 7;
    const u16 cnt = rd16(e->io + 0x08 + 2 * bg);
    if (e->id == 1 && mode >= 6) {
        return -1;
    }
    switch (table[mode][bg]) {
    case 0: return TEXT_BG;
    case 1: return AFFINE;
    case 2: return !(cnt & 0x80) ? AFFINE_EXT : (cnt & 4) ? BITMAP_DIRECT : BITMAP256;
    case 3: return LARGE_BITMAP;
    default: return -1;
    }
}

/* --- Objekte --- */

static const u8 obj_w[3][4] = {{8, 16, 32, 64}, {16, 32, 32, 64}, {8, 8, 16, 32}};
static const u8 obj_h[3][4] = {{8, 16, 32, 64}, {8, 8, 16, 32}, {16, 32, 32, 64}};

static void collect_objects(const Eng *e)
{
    nobjs = 0;
    if (!(e->dispcnt & 0x1000)) {
        return;
    }
    for (int i = 0; i < 128; ++i) {
        const u8 *entry = e->oam + 8 * i;
        const u16 a0 = rd16(entry), a1 = rd16(entry + 2), a2 = rd16(entry + 4);
        const int affine = (a0 & 0x100) != 0;
        const unsigned shape = a0 >> 14, size = a1 >> 14;
        Obj *o = &objs[nobjs];
        int x = a1 & 0x1ff;
        if ((!affine && (a0 & 0x200)) || shape == 3) {
            continue;
        }
        x = x >= 256 ? x - 512 : x;
        o->w = obj_w[shape][size];
        o->h = obj_h[shape][size];
        o->bw = o->w << (affine && (a0 & 0x200) ? 1 : 0);
        o->bh = o->h << (affine && (a0 & 0x200) ? 1 : 0);
        o->y = a0 & 0xff;
        if (x + o->bw <= 0 || (o->y >= H && o->y + o->bh <= 256)) {
            continue;
        }
        o->x = (int16_t)x;
        o->a0 = a0;
        o->a1 = a1;
        o->a2 = a2;
        o->affine = (u8)affine;
        o->mode = (a0 >> 10) & 3;
        o->prio = (a2 >> 10) & 3;
        if (affine) {
            const u8 *group = e->oam + 32 * ((a1 >> 9) & 31);
            o->pa = (int16_t)rd16(group + 6);
            o->pb = (int16_t)rd16(group + 14);
            o->pc = (int16_t)rd16(group + 22);
            o->pd = (int16_t)rd16(group + 30);
        }
        ++nobjs;
    }
}

/* Die Adresse einer Kachelspalte (8 Punkte) bzw. bei Bitmaps der Zeile. */
static u32 obj_address(const Eng *e, const Obj *o, int tx, int ty)
{
    const u32 tile = o->a2 & 0x3ff;
    if (o->mode == 3) {
        if (e->dispcnt & 0x40) {
            const u32 boundary = e->id == 0 && (e->dispcnt & (1u << 22)) ? 256 : 128;
            return tile * boundary + (u32)(ty * o->w + tx) * 2u;
        } else {
            const u32 m = (e->dispcnt & 0x20) ? 0x1f : 0x0f, width = (e->dispcnt & 0x20) ? 256 : 128;
            return (tile & m) * 0x10u + (tile & ~m) * 0x80u + ((u32)ty * width + (u32)tx) * 2u;
        }
    }
    if (o->a0 & 0x2000) {
        return ((e->dispcnt & 0x10) ? tile * (32u << ((e->dispcnt >> 20) & 3)) +
                                          (u32)((ty >> 3) * (o->w >> 3) + (tx >> 3)) * 64u
                                    : (tile & ~1u) * 32u + (u32)(ty >> 3) * 1024u + (u32)(tx >> 3) * 64u) +
               (u32)(ty & 7) * 8u;
    }
    return ((e->dispcnt & 0x10)
                ? tile * (32u << ((e->dispcnt >> 20) & 3)) + (u32)((ty >> 3) * (o->w >> 3) + (tx >> 3)) * 32u
                : tile * 32u + (u32)(ty >> 3) * 1024u + (u32)(tx >> 3) * 32u) +
           (u32)(ty & 7) * 4u;
}

static u16 obj_texel(const Eng *e, const Obj *o, const u16 *pal, int tx, int ty)
{
    const u32 a = obj_address(e, o, tx, ty);
    unsigned index;
    if (o->mode == 3) {
        const u16 c = rd16(at(e, e->obj, a));
        return (c & OPAQUE) ? c : 0;
    }
    if (o->a0 & 0x2000) {
        index = *at(e, e->obj, a + (u32)(tx & 7));
    } else {
        index = *at(e, e->obj, a + (u32)(tx & 7) / 2);
        index = (tx & 1) ? index >> 4 : index & 15;
    }
    return index ? pal[index] | OPAQUE : 0;
}

static inline void put(const Obj *o, int sx, u16 c)
{
    if (!(obj_color[sx] & OPAQUE) || o->prio < (obj_attr[sx] & 3)) {
        obj_color[sx] = c;
        obj_attr[sx] = o->prio | (o->mode == 1 || o->mode == 3 ? 4 : 0);
    }
}

/* Liefert Bits: welche Prioritaeten vorkommen, Bit 4: Objektfenster, Bit 5: mischende Objekte. */
static unsigned objects(const Eng *e, int line)
{
    unsigned used = 0;
    for (int i = 0; i < nobjs; ++i) {
        const Obj *o = &objs[i];
        const int dy = (line - o->y) & 0xff;
        const u16 *pal;
        int first, last;
        if (dy >= o->bh) {
            continue;
        }
        if (used == 0) {
            memset(obj_color, 0, sizeof(obj_color));
            memset(obj_window, 0, sizeof(obj_window));
        }
        used |= o->mode == 2 ? 0x10u : (1u << o->prio) | (o->mode ? 0x20u : 0u);
        pal = !(o->a0 & 0x2000) ? e->obj_pal + (o->a2 >> 12) * 16u
              : (e->dispcnt & (1u << 31)) ? (const u16 *)at(e, e->obj_ext, (o->a2 >> 12) * 512u)
                                          : e->obj_pal;
        first = o->x < 0 ? -o->x : 0;
        last = o->x + o->bw > W ? W - o->x : o->bw;
        if (o->affine) {
            const int ry = dy - o->bh / 2;
            for (int dx = first; dx < last; ++dx) {
                const int rx = dx - o->bw / 2;
                const int tx = ((o->pa * rx + o->pb * ry) >> 8) + o->w / 2;
                const int ty = ((o->pc * rx + o->pd * ry) >> 8) + o->h / 2;
                u16 c;
                if (tx < 0 || tx >= o->w || ty < 0 || ty >= o->h || (c = obj_texel(e, o, pal, tx, ty)) == 0) {
                    continue;
                }
                if (o->mode == 2) {
                    obj_window[o->x + dx] = 1;
                } else {
                    put(o, o->x + dx, c);
                }
            }
            continue;
        }
        {
            const int ty = (o->a1 & 0x2000) ? o->h - 1 - dy : dy, flip = (o->a1 & 0x1000) != 0;
            for (int cell = first >> 3; cell < (last + 7) >> 3; ++cell) {
                const int tx = flip ? o->w - 8 - cell * 8 : cell * 8;
                const u8 *p = at(e, e->obj, obj_address(e, o, tx, ty));
                u16 c[8];
                u32 bits = 0;
                if (o->mode == 3) {
                    memcpy(c, p, 16);
                } else if (o->a0 & 0x2000) {
                    if ((((const u32 *)p)[0] | ((const u32 *)p)[1]) == 0) {
                        continue;
                    }
                    for (int k = 0; k < 8; ++k) c[k] = p[k] ? pal[p[k]] | OPAQUE : 0;
                } else {
                    bits = *(const u32 *)p;
                    if (bits == 0) {
                        continue;
                    }
                    for (int k = 0; k < 8; ++k, bits >>= 4) c[k] = (bits & 15) ? pal[bits & 15] | OPAQUE : 0;
                }
                for (int k = 0; k < 8; ++k) {
                    const int dx = cell * 8 + k;
                    const u16 v = c[flip ? 7 - k : k];
                    if ((v & OPAQUE) && dx >= first && dx < last) {
                        if (o->mode == 2) {
                            obj_window[o->x + dx] = 1;
                        } else {
                            put(o, o->x + dx, v);
                        }
                    }
                }
            }
        }
    }
    return used;
}

/* --- Fenster und Mischen --- */

static void window_y_step(KhdaysGpu2dState *state, const u8 *io, int line)
{
    for (int w = 0; w < 2; ++w) {
        const u16 winv = rd16(io + 0x44 + 2 * w);
        if ((line & 0xff) == (winv & 0xff)) {
            state->win_y[w] = 0;
        } else if ((line & 0xff) == (winv >> 8)) {
            state->win_y[w] = 1;
        }
    }
}

static void window_fill(u16 winh, u8 value)
{
    const int x1 = winh >> 8;
    int x2 = winh & 0xff;
    if (winh == 0) {
        return;
    }
    x2 = x2 == 0 ? 256 : x2;
    if (x1 > x2) {
        memset(mask + x1, value, (size_t)(W - x1));
        memset(mask, value, (size_t)x2);
    } else {
        memset(mask + x1, value, (size_t)(x2 - x1));
    }
}

#define SPREAD 0x03e07c1fu
static inline u32 spread(u32 c) { return (c | c << 16) & SPREAD; }
static inline u32 fold(u32 s) { return (s | s >> 16) & 0x7fffu; }
static inline u32 blend(u32 a, u32 b, u32 eva, u32 evb)
{
    u32 t = (spread(a) * eva + spread(b) * evb) >> 4;
    const u32 over = t & 0x04008020u;
    t |= over - (over >> 5);
    return fold(t & SPREAD);
}
static inline u32 brighten(u32 a, u32 evy) { return fold(spread(a) + ((((SPREAD - spread(a)) * evy) >> 4) & SPREAD)); }
static inline u32 darken(u32 a, u32 evy) { return fold(spread(a) - (((spread(a) * evy) >> 4) & SPREAD)); }
static inline u32 coefficient(u32 v) { return (v &= 31) > 16 ? 16 : v; }

static inline u16 to5551(u32 c) { return (u16)((c & 31) << 11 | (c & 0x3e0) << 1 | (c >> 9 & 0x3e) | 1); }
static inline u32 to8888(u32 c)
{
    const u32 r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31;
    return (r << 3 | r >> 2) << 24 | (g << 3 | g >> 2) << 16 | (b << 3 | b >> 2) << 8 | 0xffu;
}

/* Eintraege in top/second: Farbe in Bits 0-14, Ebenenbit in 16-21, Bit 22: mischendes Objekt. */
#define LAYER(n) (0x10000u << (n))
typedef struct Blend {
    u32 cnt, eva, evb, evy, effect;
} Blend;

static inline u32 apply(const Blend *b, u32 t, u32 s, unsigned m)
{
    if (m & 0x20) {
        const u32 is_second = b->cnt & (s >> 8 & 0x3f00u);
        if ((t & 0x400000u) && is_second) {
            return blend(t & 0x7fff, s & 0x7fff, b->eva, b->evb);
        }
        if (b->cnt & (t >> 16 & 0x3fu)) {
            if (b->effect == 1 && is_second) return blend(t & 0x7fff, s & 0x7fff, b->eva, b->evb);
            if (b->effect == 2) return brighten(t & 0x7fff, b->evy);
            if (b->effect == 3) return darken(t & 0x7fff, b->evy);
        }
    }
    return t & 0x7fff;
}

/* Ein Punkt, an dem das 3D vorkommt: die beiden Ebenen dazu. */
static inline void with3d(const Blend *b, int x, u16 *back, u32 *front)
{
    const u32 t = top[x], s = second[x], m = mask[x];
    if (t & LAYER(0)) {
        *back = to5551(apply(b, below[x], below2[x], m));
        *front = 0;
        if ((m & 0x20) && (b->cnt & 1)) {
            if (b->effect == 2) *front = (b->evy * 255 / 16) * 0x01010101u;
            if (b->effect == 3) *front = b->evy * 255 / 16;
        }
    } else if ((s & LAYER(0)) && (m & 0x20) && (b->cnt & 0x100) &&
               ((t & 0x400000u) || ((b->cnt & (t >> 16 & 0x3f)) && b->effect == 1))) {
        const u32 c = to8888(t);
        u32 out = 255 - b->evb * 255 / 16;
        for (int k = 8; k < 32; k += 8) out |= ((c >> k & 255) * b->eva / 16) << k;
        *front = out;
        *back = to5551(below[x]);
    } else {
        *front = to8888(apply(b, t, s, m));
        *back = 1;
    }
}

/* Die sichtbaren Kacheln einer Textebene an hdtext.c melden */
static void text_scan(const Eng *e, int bg)
{
    const u16 cnt = rd16(e->io + 0x08 + 2 * bg);
    const u32 hofs = rd16(e->io + 0x10 + 4 * bg) & 0x1ff, vofs = rd16(e->io + 0x12 + 4 * bg) & 0x1ff;
    const unsigned size = cnt >> 14;
    const u32 chars = e->char_base + ((cnt >> 2) & 15) * 0x4000u;
    if (cnt & 0xc0) return; /* 256 Farben oder Mosaik */
    for (u32 r = 0; r < 25; ++r) {
        const u32 y = (vofs / 8 + r) & ((size & 2) ? 63 : 31);
        for (u32 c = 0; c < 33; ++c) {
            const u32 x = (hofs / 8 + c) & ((size & 1) ? 63 : 31);
            const u32 screen = e->screen_base + ((cnt >> 8) & 31) * 0x800u + ((y >> 5) * ((size & 1) ? 2u : 1u) + (x >> 5)) * 0x800u;
            const u16 entry = *(const u16 *)at(e, e->bg, screen + (y & 31) * 64u + (x & 31) * 2u);
            if (entry & 0xc00) continue;
            kh_text_tile(bg, at(e, e->bg, chars + (entry & 0x3ff) * 32u), (int)(c * 8) - (int)(hofs & 7), (int)(r * 8) - (int)(vofs & 7),
                         e->bg_pal + (entry >> 12) * 16u);
        }
    }
}

/* Was von den Buchstaben dieser Zeile nicht verdeckt ist */
static void text_seen(KhLetters *t, int line, unsigned have, const unsigned *prio, int objects_on, int windows)
{
    for (int x = 0; x < W; ++x) {
        const u16 id = kh_letter_at[line][x];
        KhLetter *l;
        int n, open = 1;
        if (id == 0) continue;
        l = &t->l[id - 1];
        n = l->layer;
        if (windows && !(mask[x] >> n & 1)) continue;
        for (int m = 0; m < 4 && open; ++m) {
            if (m != n && (have >> m & 1) && (prio[m] < prio[n] || (prio[m] == prio[n] && m < n)) && layer[m][8 + x]) open = 0;
        }
        if (objects_on && (obj_color[x] & OPAQUE) && (obj_attr[x] & 3) <= prio[n]) open = 0;
        l->seen = (u16)(l->seen + open);
        l->effect = (u16)(l->effect + (!windows || (mask[x] & 0x20)));
    }
}

static void text_colours(KhLetters *t, const Blend *b)
{
    for (int i = 0; i < t->n; ++i) {
        KhLetter *l = &t->l[i];
        const int on = !l->label && b->effect != 0 && (b->cnt >> l->layer & 1) && l->effect * 2 >= l->total;
        int a = 128;
        for (int k = 0; k < 3; ++k) {
            int c = l->colour >> (5 * k) & 31;
            if (on && b->effect == 2) c += (31 - c) * (int)b->evy / 16;
            if (on && b->effect == 3) c -= c * (int)b->evy / 16;
            l->rgba[k] = (u8)((c * 128 + 15) / 31);
        }
        if (on && b->effect == 1) a = 128 * (int)b->eva / 16;
        l->rgba[3] = (u8)a;
    }
}

void kh_2d_engine(const KhdaysGpuInput *in, KhdaysGpu2dState *state, int engine, uint16_t *back, uint32_t *front,
                  Kh2dResult *result, const struct KhHud *hud, int blue, uint16_t *label)
{
    Eng e;
    Blend b;
    unsigned display, prio[4], windows;
    int32_t ref[2][2];
    int kind[4], is3d;
    u32 backdrop;
    memset(&e, 0, sizeof(e));
    e.in = in;
    e.id = engine;
    e.io = in->io + (engine ? 0x1000 : 0);
    e.bg_pal = (const u16 *)(in->palette + (engine ? 0x400 : 0));
    e.obj_pal = e.bg_pal + 0x100;
    e.oam = in->oam + (engine ? 0x400 : 0);
    e.bg = engine ? KHDAYS_AREA_BBG : KHDAYS_AREA_ABG;
    e.obj = engine ? KHDAYS_AREA_BOBJ : KHDAYS_AREA_AOBJ;
    e.bg_ext = engine ? KHDAYS_AREA_BBGEXT : KHDAYS_AREA_ABGEXT;
    e.obj_ext = engine ? KHDAYS_AREA_BOBJEXT : KHDAYS_AREA_AOBJEXT;
    e.dispcnt = rd32(e.io);
    if (engine == 0) {
        e.char_base = ((e.dispcnt >> 24) & 7) * 0x10000u;
        e.screen_base = ((e.dispcnt >> 27) & 7) * 0x10000u;
    }
    if (hud != NULL && hud->menu) {
        e.dispcnt &= ~0x1e00u; /* nur das 3D (Roxas) bleibt */
    } else if (hud != NULL && hud->over) {
        e.dispcnt &= ~0x1200u; /* Auswahl und Funke */
    }
    display = (e.dispcnt >> 16) & (engine ? 1 : 3);
    is3d = engine == 0 && front != NULL && display == 1 && (e.dispcnt & 0x188) == 0x108;
    b.cnt = rd16(e.io + 0x50);
    b.eva = coefficient(rd16(e.io + 0x52));
    b.evb = coefficient(rd16(e.io + 0x52) >> 8);
    b.evy = coefficient(rd16(e.io + 0x54));
    b.effect = (b.cnt >> 6) & 3;
    windows = (e.dispcnt >> 13) & 7;
    backdrop = (e.bg_pal[0] & 0x7fff) | LAYER(5);
    result->has3d = is3d;
    result->blend3d = (b.cnt & 0x3e00) != 0;
    result->hofs3d = (int)((rd16(e.io + 0x10) & 0x1ff) ^ 0x100) - 0x100;
    result->bright = rd16(e.io + 0x6c);
    extern int khdays_overlay_loaded(int id);
    result->movie = !is3d && display == 1 && (e.dispcnt & 7) == 3 && khdays_overlay_loaded(24);
    for (int n = 0; n < 2; ++n) {
        ref[n][0] = (int32_t)(rd32(e.io + 0x28 + 0x10 * n) << 4) >> 4;
        ref[n][1] = (int32_t)(rd32(e.io + 0x2c + 0x10 * n) << 4) >> 4;
    }
    for (int n = 0; n < 4; ++n) {
        kind[n] = (e.dispcnt & (0x100u << n)) ? bg_kind(&e, n) : -1;
        prio[n] = rd16(e.io + 0x08 + 2 * n) & 3;
    }
    if (engine == 0 && (e.dispcnt & 8)) {
        kind[0] = -1; /* BG0 ist das 3D */
    }
    collect_objects(&e);
    kh_text_begin(engine);
    if (kh_hd_text && display == 1 && !(e.dispcnt & 0x80)) {
        for (int n = 0; n < 4; ++n) {
            if (kind[n] == TEXT_BG && !(is3d && (n == 0 || prio[0] <= prio[n]))) text_scan(&e, n);
        }
        kh_text_place(engine, hud != NULL ? hud->deck : 0);
    }

    for (int line = 0; line < H; ++line, back += W, front += is3d ? W : 0) {
        unsigned have = 0, used, effects;
        window_y_step(state, e.io, line);
        if (display == 0 || (display == 1 && (e.dispcnt & 0x80))) {
            memset(back, 0xff, W * 2);
            continue;
        }
        if (display == 2) {
            const u16 *bank = (const u16 *)in->bank[(e.dispcnt >> 18) & 3] + line * W;
            for (int x = 0; x < W; ++x) back[x] = to5551(bank[x]);
            continue;
        }
        if (display == 3) {
            for (int x = 0; x < W; ++x) back[x] = 1;
            continue;
        }
        for (int n = 0; n < 4; ++n) {
            const u16 cnt = rd16(e.io + 0x08 + 2 * n), mosaic = rd16(in->io + 0x4c + (engine ? 0x1000 : 0));
            const int mw = (mosaic & 15) + 1, mh = ((mosaic >> 4) & 15) + 1;
            const int src = (cnt & 0x40) ? line - line % mh : line;
            u16 *out = layer[n] + 8;
            if (kind[n] < 0 || (kind[n] != TEXT_BG && n < 2)) {
                continue;
            }
            memset(layer[n], 0, sizeof(layer[n]));
            if (kind[n] == TEXT_BG) {
                if (!text_bg(&e, n, src, out)) continue;
            } else {
                const int32_t pb = (int16_t)rd16(e.io + 0x22 + 0x10 * (n - 2)), pd = (int16_t)rd16(e.io + 0x26 + 0x10 * (n - 2));
                if (!affine_bg(&e, n, kind[n], ref[n - 2][0] + pb * src, ref[n - 2][1] + pd * src, out)) continue;
            }
            if ((cnt & 0x40) && mw > 1) {
                for (int x = 0; x < W; ++x) out[x] = out[x - x % mw];
            }
            have |= 1u << n;
        }
        if (kh_letter_row[line]) {
            for (int x = 0; x < W; ++x) {
                const u16 id = kh_letter_at[line][x];
                if (id) layer[kh_letters[engine].l[id - 1].layer][8 + x] = kh_letters[engine].l[id - 1].under;
            }
        }
        if (hud != NULL && hud->deck != 0 && line >= hud->deck) { /* das Kommandomenue zeichnet hud.c, die Schrift nimmt es mit */
            u16 *out = label + (line - (H - KH_LABEL_H)) * KH_LABEL_W;
            for (int x = 0; x < KH_LABEL_W; ++x) {
                const u16 c = (have & 2) ? layer[1][8 + x] : 0;
                out[x] = c ? to5551(c) : 0;
            }
            memset(layer[1] + 8, 0, KH_LABEL_W * 2);
            memset(layer[3] + 8, 0, KH_LABEL_W * 2);
        }
        if (hud != NULL && hud->gauge && line >= 136) {
            memset(layer[3] + 8 + 160, 0, 96 * 2);
        }
        if (kh_2d_objects_only && (have & 2) && line < 180) {
            for (int x = 0; x < W; ++x) layer[1][8 + x] = kh_2d_objects_only[line * W + x] | OPAQUE;
        }
        used = objects(&e, line);
        effects = (b.effect != 0 && (b.cnt & 0x3f)) || (used & 0x20);

        if (!windows && !effects) { /* der haeufige Fall: von hinten nach vorn uebermalen */
            u16 *const plain = (u16 *)top;
            if (kh_letter_row[line]) text_seen(&kh_letters[engine], line, have, prio, (used & 15) != 0, 0);
            int above = 0;
            for (int x = 0; x < W; ++x) plain[x] = (u16)backdrop;
            for (int p = 3; p >= 0; --p) {
                for (int n = 3; n >= 0; --n) {
                    if (is3d && n == 0 && prio[0] == (unsigned)p) {
                        for (int x = 0; x < W; ++x) back[x] = to5551(plain[x]);
                        memset(plain, 0, W * 2);
                        above = 1;
                    } else if ((have >> n & 1) && prio[n] == (unsigned)p) {
                        const u16 *s = layer[n] + 8;
                        for (int x = 0; x < W; ++x) {
                            if (s[x]) plain[x] = s[x];
                        }
                    }
                }
                if (used >> p & 1) {
                    for (int x = 0; x < W; ++x) {
                        if ((obj_color[x] & OPAQUE) && (obj_attr[x] & 3) == p) plain[x] = obj_color[x];
                    }
                }
            }
            if (above) {
                for (int x = 0; x < W; ++x) front[x] = (plain[x] & OPAQUE) ? to8888(plain[x]) : 0;
            } else {
                for (int x = 0; x < W; ++x) back[x] = to5551(plain[x]);
                if (kh_2d_objects_only && line < 180) { /* darunter die Zeile mit den Rechten, sie steht im Bild des Spiels */
                    for (int x = 0; x < W; ++x) {
                        if (!(used & 15) || !(obj_color[x] & OPAQUE)) back[x] &= 0xfffe;
                    }
                }
            }
            continue;
        }

        if (windows) {
            const u16 winin = rd16(e.io + 0x48), winout = rd16(e.io + 0x4a);
            memset(mask, winout & 0x3f, W);
            if ((windows & 4) && (used & 0x10)) {
                for (int x = 0; x < W; ++x) {
                    if (obj_window[x]) mask[x] = (winout >> 8) & 0x3f;
                }
            }
            if ((windows & 2) && state->win_y[1]) window_fill(rd16(e.io + 0x42), (winin >> 8) & 0x3f);
            if ((windows & 1) && state->win_y[0]) window_fill(rd16(e.io + 0x40), winin & 0x3f);
        } else {
            memset(mask, 0x3f, W);
        }
        if (kh_letter_row[line]) text_seen(&kh_letters[engine], line, have, prio, (used & 15) != 0, 1);
        for (int x = 0; x < W; ++x) {
            top[x] = second[x] = backdrop;
        }
        if (is3d) {
            memset(below, 0, sizeof(below));
        }
        for (int p = 3; p >= 0; --p) {
            for (int n = 3; n >= 0; --n) {
                if (prio[n] != (unsigned)p) {
                    continue;
                }
                if (is3d && n == 0) {
                    for (int x = 0; x < W; ++x) {
                        below[x] = top[x];
                        below2[x] = second[x];
                        if (mask[x] & 1) {
                            second[x] = top[x];
                            top[x] = THREED | LAYER(0);
                        }
                    }
                } else if (have >> n & 1) {
                    const u16 *s = layer[n] + 8;
                    for (int x = 0; x < W; ++x) {
                        if (s[x] && (mask[x] >> n & 1)) {
                            second[x] = top[x];
                            top[x] = (s[x] & 0x7fffu) | LAYER(n);
                        }
                    }
                }
            }
            if (used >> p & 1) {
                for (int x = 0; x < W; ++x) {
                    if ((obj_color[x] & OPAQUE) && (obj_attr[x] & 3) == p && (mask[x] & 0x10)) {
                        second[x] = top[x];
                        top[x] = (obj_color[x] & 0x7fffu) | LAYER(4) | (obj_attr[x] & 4 ? 0x400000u : 0);
                    }
                }
            }
        }
        if (is3d) {
            for (int x = 0; x < W; ++x) with3d(&b, x, &back[x], &front[x]);
        } else {
            for (int x = 0; x < W; ++x) back[x] = to5551(apply(&b, top[x], second[x], mask[x]));
            if (kh_2d_objects_only && line < 180) {
                const int hidden = b.effect == 1 && b.eva == 0 && (b.cnt & 0x10); /* die Knoepfe sind noch nicht eingeblendet */
                for (int x = 0; x < W; ++x) {
                    /* rechts laufen die Balken der Knoepfe ins Weiss des alten Bildes aus */
                    if (hidden || !(top[x] & LAYER(4)) || (x >= 122 && (back[x] & 0xe738) == 0xe738)) back[x] &= 0xfffe;
                }
            }
        }
    }
    if (blue) { /* Rot der Menues wird zum Blau von KH2; Haut und Haar sind nicht so satt */
        back -= W * H; /* die Zeilenschleife hat ihn weitergesetzt */
        for (int i = 0; i < W * H; ++i) {
            const u32 c = back[i], r = c >> 11 & 31, g = c >> 6 & 31, bl = c >> 1 & 31;
            const u32 m = g > bl ? g : bl, apart = m - (g > bl ? bl : g);
            /* auch das blassere Rot getoenter Bilder (gewaehlter Speicherplatz): dort sind Gruen und Blau gleich stark */
            if (r > 2 * m + 2 || (apart <= 1 && 5 * r > 7 * m)) back[i] = (u16)((bl << 11) | (c & 0x7c0) | (r << 1) | (c & 1));
        }
    }
    for (int line = H; line < 263; ++line) {
        window_y_step(state, e.io, line);
    }
    text_colours(&kh_letters[engine], &b);
}
