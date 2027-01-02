/* Ausgabe ueber den Grafikchip (citro3d): die 3D-Listen aus gfx/g3d.h und die 2D-Ebenen aus fast2d.c. */
#include <stdlib.h>
#include <3ds.h>
#include <citro3d.h>
#include <math.h>
#include <string.h>
#include "gpu.h"
#include "../build/port/runtime/core/window.h"
#include "hdtext.h"
#include "kh3ds.h"
#include "kh_shbin.h"
#include "mods.h"
#include "skin.h"

typedef KhVtx Vtx;

#define MAX_VERTS 32768
#define MAX_INDICES 65536
#define QUAD_VERTS 256

KhVideo kh_video = {.wide = 1, .smooth = 1, .figures = 140, .aa = 2};
static C3D_RenderTarget *target[2]; /* oben, unten */
static int aa_now; /* 0: 400 Punkte breit; 1: 800; 2: 800 und doppelt so hoch gerechnet */
static DVLB_s *dvlb;
static shaderProgram_s program;
static int u_map, u_zmap, u_drop, u_plane;
static Vtx *verts, *quads;
static u16 *indices;
static int nquads;
static C3D_Tex tex_back[2], tex_front, tex_toon;

#define TRANSFER (GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | \
    GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB565))

/* --- Texturen ---------------------------------------------------------------- */

typedef struct Entry {
    C3D_Tex tex;
    u32 param, pltt, hash, generation, used;
    int live;
    u8 odd; /* 1, 2: der linke und rechte, der obere und untere Rand passen nicht aneinander */
} Entry;
#define ENTRIES 512
static Entry entries[ENTRIES];
u64 kh_prepare_ticks;
static u32 frame_no, decoded, live_bytes;
static u8 *scratch; /* Rohdaten einer Textur am Stueck */
#define SCRATCH 0x80000u
static u8 morton[64];

static void fetch(const KhdaysVramPages *vram, int area, u32 limit, u32 address, u32 bytes, u8 *out)
{
    while (bytes != 0) {
        const u32 a = address % limit;
        const u8 *page = vram->page[area][a / KHDAYS_VRAM_PAGE];
        u32 n = KHDAYS_VRAM_PAGE - a % KHDAYS_VRAM_PAGE;
        n = n > bytes ? bytes : n;
        if (page != NULL) {
            memcpy(out, page + a % KHDAYS_VRAM_PAGE, n);
        } else {
            memset(out, 0, n);
        }
        out += n;
        address += n;
        bytes -= n;
    }
}

static u32 hash_words(u32 h, const void *data, u32 bytes)
{
    const u32 *p = data;
    for (u32 n = bytes / 4; n != 0; --n) {
        h = (h ^ *p++) * 0x01000193u;
        h ^= h >> 15;
    }
    return h;
}

static inline u16 rgb5a1(u32 c) { return (u16)((c & 31) << 11 | (c & 0x3e0) << 1 | (c >> 9 & 0x3e)); }
static inline u32 rgba8(u32 c, u32 a)
{
    const u32 r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31;
    return (r << 3 | r >> 2) << 24 | (g << 3 | g >> 2) << 16 | (b << 3 | b >> 2) << 8 | a;
}

/* Quelldaten holen: Bilddaten, bei Format 5 die Blockinfos, dann die Palette. Liefert die Laenge. */
static u32 gather(const KhdaysVramPages *vram, u32 param, u32 pltt, u32 *pal_at)
{
    static const u8 bits[8] = {0, 8, 2, 4, 8, 2, 8, 16};
    static const u16 colours[8] = {0, 32, 4, 16, 256, 0, 8, 0};
    const u32 base = (param & 0xffff) * 8, format = param >> 26 & 7;
    const u32 w = 8u << (param >> 20 & 7), h = 8u << (param >> 23 & 7);
    u32 bytes = w * h * bits[format] / 8;
    if (bytes + 0x20000 > SCRATCH) {
        return 0;
    }
    fetch(vram, KHDAYS_AREA_TEX, 0x80000, base, bytes, scratch);
    *pal_at = bytes;
    if (format == 5) {
        const u32 slot1 = 0x20000 + ((base & 0x1ffff) / 2) + (base >= 0x40000 ? 0x10000 : 0);
        u32 last = 0;
        fetch(vram, KHDAYS_AREA_TEX, 0x80000, slot1, bytes / 2, scratch + bytes);
        for (u32 i = 0; i < bytes / 4; ++i) {
            const u16 info = ((const u16 *)(scratch + bytes))[i];
            const u32 end = (info & 0x3fffu) * 4 + ((info >> 14) & 1 ? 4 : 8);
            last = end > last ? end : last;
        }
        bytes += bytes / 2;
        *pal_at = bytes;
        last = (last + 3) & ~3u;
        fetch(vram, KHDAYS_AREA_TEXPAL, 0x18000, pltt * 16, last, scratch + bytes);
        return bytes + last;
    }
    fetch(vram, KHDAYS_AREA_TEXPAL, 0x18000, pltt * (format == 2 ? 8 : 16), colours[format] * 2u, scratch + bytes);
    return bytes + colours[format] * 2u;
}

/* Durchsichtige Punkte bekommen die Farbe ihrer Nachbarn, sonst zoege das Weichzeichnen dunkle Raender. */
static void bleed(u16 *t, u32 w, u32 h)
{
#define AT(x, y) t[((y) & ~7u) * w + ((x) & ~7u) * 8 + morton[((y) & 7) * 8 + ((x) & 7)]]
    for (u32 y = 0; y < h; ++y) {
        for (u32 x = 0; x < w; ++x) {
            u16 *const p = &AT(x, y);
            u32 r = 0, g = 0, b = 0, n = 0;
            if (*p & 1) {
                continue;
            }
            for (int k = 0; k < 8; ++k) {
                static const s8 dx[8] = {1, -1, 0, 0, 1, 1, -1, -1}, dy[8] = {0, 0, 1, -1, 1, -1, 1, -1};
                const u32 c = AT((x + (u32)dx[k]) & (w - 1), (y + (u32)dy[k]) & (h - 1));
                if (c & 1) {
                    r += c >> 11;
                    g += c >> 6 & 31;
                    b += c >> 1 & 31;
                    ++n;
                }
            }
            if (n != 0) {
                *p = (u16)((r / n) << 11 | (g / n) << 6 | (b / n) << 1);
            }
        }
    }
#undef AT
}

/* Die kleineren Stufen: ohne sie flimmern ferne Flaechen, und der Grafikchip liest viel mehr als noetig.
 * In einer Kachel liegen je 2x2 Punkte hintereinander, vier Kacheln werden zu einer. */
static void smaller(C3D_Tex *tex)
{
    u32 w = tex->width, h = tex->height;
    const void *from = tex->data;
    for (int n = 1; n <= tex->maxLevel; ++n, w /= 2, h /= 2) {
        u32 size;
        void *const to = C3D_Tex2DGetImagePtr(tex, n, &size);
        const u32 across = w / 8;
        for (u32 tile = 0; tile < (w / 16) * (h / 16); ++tile) {
            const u32 tx = tile % (w / 16), ty = tile / (w / 16);
            for (u32 q = 0; q < 4; ++q) {
                const u32 source = ((2 * ty + (q >> 1)) * across + 2 * tx + (q & 1)) * 64, target_at = tile * 64 + q * 16;
                for (u32 k = 0; k < 16; ++k) {
                    u32 r = 0, g = 0, b = 0, a = 0;
                    if (tex->fmt == GPU_RGBA8) {
                        const u32 *const s = (const u32 *)from + source + k * 4;
                        for (u32 i = 0; i < 4; ++i) {
                            const u32 f = s[i] & 255;
                            a += f;
                            r += (s[i] >> 24) * f;
                            g += (s[i] >> 16 & 255) * f;
                            b += (s[i] >> 8 & 255) * f;
                        }
                        ((u32 *)to)[target_at + k] = a == 0 ? s[0] & ~255u : r / a << 24 | g / a << 16 | b / a << 8 | (a + 2) / 4;
                    } else {
                        const u16 *const s = (const u16 *)from + source + k * 4;
                        for (u32 i = 0; i < 4; ++i) {
                            if (!(s[i] & 1)) continue;
                            ++a;
                            r += s[i] >> 11;
                            g += s[i] >> 6 & 31;
                            b += s[i] >> 1 & 31;
                        }
                        if (a == 4) ((u16 *)to)[target_at + k] = (u16)((r + 2) / 4 << 11 | (g + 2) / 4 << 6 | (b + 2) / 4 << 1 | 1);
                        else ((u16 *)to)[target_at + k] = a == 0 ? s[0] : (u16)(r / a << 11 | g / a << 6 | b / a << 1 | (a >= 2));
                    }
                }
            }
        }
        from = to;
    }
}

static void decode(C3D_Tex *tex, u32 param, const u8 *src, u32 pal_at)
{
    const u32 format = param >> 26 & 7, w = 8u << (param >> 20 & 7), h = 8u << (param >> 23 & 7);
    const u16 *pal = (const u16 *)(src + pal_at);
    const int clear0 = param >> 29 & 1;
    u16 *out16 = tex->data;
    u32 *out32 = tex->data;
    static u32 lut[256];
    if (format == 1) {
        for (u32 i = 0; i < 256; ++i) {
            const u32 a = (i >> 5) * 4 + (i >> 6);
            lut[i] = rgba8(pal[i & 31], a << 3 | a >> 2);
        }
    } else if (format == 6) {
        for (u32 i = 0; i < 256; ++i) {
            const u32 a = i >> 3;
            lut[i] = rgba8(pal[i & 7], a << 3 | a >> 2);
        }
    } else if (format <= 4) {
        const u32 n = format == 2 ? 4 : format == 3 ? 16 : 256;
        for (u32 i = 0; i < n; ++i) {
            lut[i] = rgb5a1(pal[i]) | (i != 0 || !clear0);
        }
    }
    for (u32 by = 0; by < h; by += 8) {
        for (u32 bx = 0; bx < w; bx += 8) {
            for (u32 y = 0; y < 8; ++y) {
                const u32 row = (by + y) * w + bx;
                const u8 *to = morton + y * 8;
                switch (format) {
                case 1:
                case 6:
                    for (u32 x = 0; x < 8; ++x) out32[to[x]] = lut[src[row + x]];
                    break;
                case 2: {
                    u32 v = src[row / 4] | (u32)src[row / 4 + 1] << 8;
                    for (u32 x = 0; x < 8; ++x, v >>= 2) out16[to[x]] = (u16)lut[v & 3];
                    break;
                }
                case 3: {
                    u32 v = *(const u32 *)(src + row / 2);
                    for (u32 x = 0; x < 8; ++x, v >>= 4) out16[to[x]] = (u16)lut[v & 15];
                    break;
                }
                case 4:
                    for (u32 x = 0; x < 8; ++x) out16[to[x]] = (u16)lut[src[row + x]];
                    break;
                case 5:
                    for (u32 half = 0; half < 2; ++half) {
                        const u32 block = (by + y) / 4 * (w / 4) + bx / 4 + half;
                        const u16 info = ((const u16 *)(src + w * h / 4))[block];
                        const u16 *c = pal + (info & 0x3fff) * 2;
                        const u32 mode = info >> 14;
                        u32 v = src[block * 4 + (y & 3)];
                        for (u32 x = 0; x < 4; ++x, v >>= 2) {
                            const u32 i = v & 3;
                            u32 o;
                            if (i == 3 && mode < 2) {
                                o = 0;
                            } else if (i < 2 || mode == 0 || mode == 2) {
                                o = rgb5a1(c[i]) | 1u;
                            } else {
                                u32 m = 0;
                                for (int sh = 0; sh < 15; sh += 5) {
                                    const u32 a = c[0] >> sh & 31, b = c[1] >> sh & 31;
                                    m |= (mode == 1 ? (a + b) / 2 : i == 2 ? (a * 5 + b * 3) / 8 : (a * 3 + b * 5) / 8) << sh;
                                }
                                o = rgb5a1(m) | 1u;
                            }
                            out16[to[half * 4 + x]] = (u16)o;
                        }
                    }
                    break;
                default:
                    for (u32 x = 0; x < 8; ++x) {
                        const u16 c = ((const u16 *)src)[row + x];
                        out16[to[x]] = rgb5a1(c) | c >> 15;
                    }
                    break;
                }
            }
            if (format == 1 || format == 6) {
                out32 += 64;
            } else {
                out16 += 64;
            }
        }
    }
    if (kh_video.smooth && ((format >= 2 && format <= 4 && clear0) || format == 5 || format == 7)) {
        bleed(tex->data, w, h);
    }
    smaller(tex);
    C3D_TexFlush(tex);
}

/* Wiederholt sich eine Textur, mischt der Grafikchip an ihrem Rand die Gegenseite dazu. Passt die nicht (Himmel, Schilder), wird
 * daraus eine feine Linie, die der DS nicht hat: prepare_list haelt solche Raender fest, solange nichts darueber hinausgeht. */
static void colour_at(const C3D_Tex *tex, u32 x, u32 y, int *c)
{
    const u32 at = (y >> 3) * (tex->width & ~7u) * 8 + (x >> 3) * 64 + morton[(y & 7) * 8 + (x & 7)];
    if (tex->fmt == GPU_RGBA8) {
        const u32 v = ((const u32 *)tex->data)[at];
        for (int k = 0; k < 4; ++k) c[k] = (int)(v >> (k * 8) & 255);
    } else {
        const u32 v = ((const u16 *)tex->data)[at];
        for (int k = 0; k < 3; ++k) c[k + 1] = (int)(v >> (1 + k * 5) & 31) << 3;
        c[0] = (v & 1) ? 255 : 0;
    }
}

static u8 edges(const C3D_Tex *tex, u32 param)
{
    u8 odd = 0;
    for (int axis = 0; axis < 2; ++axis) {
        const u32 last = (axis ? tex->height : tex->width) - 1u, length = axis ? tex->width : tex->height;
        u32 across = 0, inside = 0;
        if ((param >> (16 + axis) & 5) != 1) { /* wiederholt, nicht gespiegelt */
            continue;
        }
        for (u32 i = 0; i < length; ++i) {
            int c[4][4];
            static const u8 where[4] = {0, 1, 1, 0}; /* Rand und die Zeile daneben, vorn und hinten */
            for (int k = 0; k < 4; ++k) {
                const u32 n = k < 2 ? where[k] : last - where[k];
                colour_at(tex, axis ? i : n, axis ? n : i, c[k]);
            }
            for (int k = 0; k < 4; ++k) {
                across += (u32)abs(c[0][k] - c[3][k]);
                inside += (u32)(abs(c[0][k] - c[1][k]) + abs(c[3][k] - c[2][k]));
            }
        }
        if (across > inside * 2 && across > length * 12) {
            odd |= (u8)(1 << axis);
        }
    }
    return odd;
}

static void drop(Entry *e)
{
    if (e->live) {
        live_bytes -= e->tex.size;
        C3D_TexDelete(&e->tex);
        e->live = 0;
    }
}

static C3D_Tex *texture(const KhdaysVramPages *vram, u32 param, u32 pltt, u32 generation)
{
    const u32 key = param & 0x3fffffffu, format = param >> 26 & 7;
    u32 slot = ((key * 0x9e3779b1u) ^ (pltt * 0x85ebca6bu)) >> 23, bytes, pal_at, hash;
    Entry *e = NULL, *oldest = NULL;
    for (u32 i = 0; i < 16; ++i) {
        Entry *const c = &entries[(slot + i) % ENTRIES];
        if (c->live && c->param == key && c->pltt == pltt) {
            e = c;
            break;
        }
        if (oldest == NULL || !c->live || (oldest->live && c->used < oldest->used)) {
            oldest = c;
        }
    }
    if (e != NULL && e->generation == generation) {
        e->used = frame_no;
        return &e->tex;
    }
    bytes = gather(vram, param, pltt, &pal_at);
    if (bytes == 0) {
        return NULL;
    }
    hash = hash_words(0x811c9dc5u, scratch, bytes);
    if (e != NULL && e->hash == hash) {
        e->generation = generation;
        e->used = frame_no;
        return &e->tex;
    }
    if (e == NULL) {
        const u16 w = (u16)(8u << (param >> 20 & 7)), h = (u16)(8u << (param >> 23 & 7));
        e = oldest;
        if (e->live && e->used == frame_no) {
            return NULL;
        }
        drop(e);
        while (!(kh_video.smooth && w > 8 && h > 8 ? C3D_TexInitMipmap : C3D_TexInit)(&e->tex, w, h, format == 1 || format == 6 ? GPU_RGBA8 : GPU_RGBA5551)) {
            Entry *old = NULL;
            for (int i = 0; i < ENTRIES; ++i) {
                if (entries[i].live && entries[i].used != frame_no && (old == NULL || entries[i].used < old->used)) {
                    old = &entries[i];
                }
            }
            if (old == NULL) {
                static int said;
                if (!said++) kh_log("Grafik: kein Speicher mehr fuer Texturen (%lu KB belegt)", live_bytes / 1024);
                return NULL;
            }
            drop(old);
        }
        e->live = 1;
        e->param = key;
        e->pltt = pltt;
        live_bytes += e->tex.size;
        C3D_TexSetFilter(&e->tex, kh_video.smooth ? GPU_LINEAR : GPU_NEAREST, kh_video.smooth ? GPU_LINEAR : GPU_NEAREST);
        C3D_TexSetFilterMipmap(&e->tex, GPU_LINEAR);
        C3D_TexSetLodBias(&e->tex, -0.5f);
        C3D_TexSetWrap(&e->tex,
                       !(param >> 16 & 1) ? GPU_CLAMP_TO_EDGE : (param >> 18 & 1) ? GPU_MIRRORED_REPEAT : GPU_REPEAT,
                       !(param >> 17 & 1) ? GPU_CLAMP_TO_EDGE : (param >> 19 & 1) ? GPU_MIRRORED_REPEAT : GPU_REPEAT);
    }
    /* Aendert sich eine Textur, darf der Grafikchip sie nicht mehr lesen: FrameBegin hat auf ihn gewartet. */
    decode(&e->tex, param, scratch, pal_at);
    e->odd = kh_video.smooth ? edges(&e->tex, param) : 0;
    ++decoded;
    e->hash = hash;
    e->generation = generation;
    e->used = frame_no;
    return &e->tex;
}

/* --- Zustand ------------------------------------------------------------------- */

static void env_reset(int from)
{
    for (int i = from; i < 6; ++i) {
        C3D_TexEnvInit(C3D_GetTexEnv(i));
    }
}

static void env_one(GPU_TEVSRC source)
{
    C3D_TexEnv *env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_Both, source, 0, 0);
    C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
    env_reset(1);
}

static int fill; /* das Titelbild: unverzerrt (400 / 256 in beide Richtungen) auf den ganzen oberen Schirm:
                    * 153,6 Zeilen ab TITLE_TOP, der Rest faellt oben und unten weg */
#define TITLE_TOP 29.0f
#define TITLE_ROWS (240.0f * 256.0f / 400.0f)

static void set_map(float left, float width, float wide, float height)
{
    if (fill) {
        C3D_FVUnifSet(GPU_VERTEX_SHADER, u_map, -2.0f / TITLE_ROWS, 1.0f + 2.0f * TITLE_TOP / TITLE_ROWS, -2.0f / 256.0f, 1.0f);
        return;
    }
    /* DS-Bildpunkt (x, y) -> Bildschirm: left + x * width / 256; wide x height: Groesse des Ziels */
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_map, -2.0f / 192.0f, 1.0f, -2.0f * width / 256.0f / wide,
                  1.0f - 2.0f * left / wide);
    (void)height;
}

static void set_buffer(const void *data)
{
    C3D_BufInfo *b = C3D_GetBufInfo();
    BufInfo_Init(b);
    BufInfo_Add(b, data, sizeof(Vtx), 3, 0x210);
}

int kh_fade_in; /* Schritte, bis das Spiel nach einem Film wieder ganz zu sehen ist (video.c) */

/* Flaeche ueber DS-Bildpunkte x0..x1, 0..192, ganz ohne Tiefe. */
static void quad(float x0, float x1, u32 rgba)
{
    static const float uv[4][2] = {{0, 1}, {0, 0.25f}, {1, 1}, {1, 0.25f}};
    Vtx *v = quads + nquads;
    if (nquads + 4 > QUAD_VERTS) {
        return;
    }
    for (int i = 0; i < 4; ++i) {
        v[i].x = i < 2 ? x0 : x1;
        v[i].y = (i & 1) ? 192.0f : 0.0f;
        v[i].z = 0;
        v[i].w = 1;
        v[i].rgba[0] = (u8)(rgba >> 24);
        v[i].rgba[1] = (u8)(rgba >> 16);
        v[i].rgba[2] = (u8)(rgba >> 8);
        v[i].rgba[3] = (u8)rgba;
        v[i].u = uv[i][0];
        v[i].v = uv[i][1];
    }
    set_buffer(quads);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_zmap, 0, -0.5f, 0, 0);
    C3D_DrawArrays(GPU_TRIANGLE_STRIP, nquads, 4);
    nquads += 4;
}

static void state_2d(int blend)
{
    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
    C3D_StencilTest(false, GPU_ALWAYS, 0, 0, 0);
    C3D_AlphaTest(false, GPU_ALWAYS, 0);
    C3D_FogGasMode(GPU_NO_FOG, GPU_PLAIN_DENSITY, false);
    if (blend == 0) {
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    } else {
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, blend == 1 ? GPU_ONE : GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA,
                       GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA);
    }
}

/* --- 3D ------------------------------------------------------------------------ */

typedef struct Batch {
    u32 key, tex, pltt;
    int first, count;
    const KhdaysG3dPolygon *poly;
    C3D_Tex *image;
    const KhSkinDraw *mesh; /* eigene Ecken und Nummern (skin.c) */
    u8 hold; /* Raender festhalten: wie Entry.odd */
} Batch;
static Batch batches[2048];
static int nbatches;

static inline u8 colour8(float c6)
{
    const int v = (int)(c6 * (255.0f / 63.0f) + 0.5f);
    return (u8)(v < 0 ? 0 : v > 255 ? 255 : v);
}

static u16 r16(const u8 *io, u32 at) { return (u16)(io[at] | io[at + 1] << 8); }

/* Die Liste in Eckpunkte und Stapel gleichen Zustands zerlegen. */
static void prepare_list(const KhdaysG3dList *list, const u8 *io, const KhdaysVramPages *vram, u32 generation)
{
    int nv = 0, ni = 0;
    const int textures = r16(io, 0x60) & 1;
    static u32 seen;
    u32 kinds = 0;
    nbatches = 0;
    for (int i = 0; i < list->npolys; ++i) {
        const KhdaysG3dPolygon *p = &list->polys[i];
        const KhdaysG3dVertex *v = &list->verts[(p->flags & KHDAYS_G3D_MESH) ? 0 : p->first];
        const u32 format = textures ? p->tex >> 26 & 7 : 0;
        const u32 alpha = p->attr >> 16 & 31;
        const u32 key = (p->attr & 0x3f00c830u) | (p->translucent ? 1u : 0u) | ((p->flags & KHDAYS_G3D_MARKER) ? 2u : 0u) |
                        (alpha == 31 ? 4u : 0u);
        const int own = format && p->replacement >= 0; /* Textur eines KH2-Modells */
        const u32 tex = format ? p->tex : 0,
                  pltt = own ? 0x80000000u | (u32)p->replacement : format && format != 7 ? p->pltt & 0x1fff : 0;
        Batch *b = nbatches > 0 ? &batches[nbatches - 1] : NULL;
        float us = 0, vs = 0;
        if (p->count < 3 || alpha == 0 || (p->flags & KHDAYS_G3D_CLIP)) { /* Drahtgitter: im Spiel bisher nicht gesehen */
            kinds |= alpha == 0 ? 8u : 0;
            continue;
        }
        const int mesh = (p->flags & KHDAYS_G3D_MESH) != 0;
        if (!mesh && (nv + p->count > MAX_VERTS || ni + (p->count - 2) * 3 > MAX_INDICES)) {
            kinds |= 16;
            break;
        }
        kinds |= (p->attr >> 4 & 3) == 2 ? 1u : (p->attr >> 4 & 3) == 3 ? 2u : 0;
        kinds |= (p->attr & 0x8000) ? 4u : 0;
        if (b == NULL || mesh || b->mesh != NULL || b->key != key || b->tex != tex || b->pltt != pltt) {
            if (nbatches == (int)(sizeof(batches) / sizeof(batches[0]))) {
                kinds |= 16;
                break;
            }
            b = &batches[nbatches++];
            b->key = key;
            b->tex = tex;
            b->pltt = pltt;
            b->first = ni;
            b->count = 0;
            b->poly = p;
            b->mesh = mesh ? kh_skin_get(list->skins, p->first) : NULL;
            b->image = own ? kh_mods_texture(p->replacement) : format ? texture(vram, tex, pltt, generation) : NULL;
            b->hold = !own && b->image != NULL && !mesh ? ((const Entry *)b->image)->odd : 0;
        }
        if (mesh) {
            b->count = b->mesh->count;
            continue;
        }
        if (format) {
            us = 1.0f / (float)(16 * (8 << (tex >> 20 & 7)));
            vs = 1.0f / (float)(16 * (8 << (tex >> 23 & 7)));
        }
        for (int k = 0; k < p->count; ++k) {
            Vtx *o = &verts[nv + k];
            o->x = v[k].x * v[k].w;
            o->y = v[k].y * v[k].w;
            o->z = (v[k].z - 1.0f) * 0.5f * v[k].w; /* vom fernen Ende: der Grafikchip rechnet nur mit 16 Bit Mantisse */
            o->w = v[k].w;
            o->rgba[0] = colour8(v[k].r);
            o->rgba[1] = colour8(v[k].g);
            o->rgba[2] = colour8(v[k].b);
            o->rgba[3] = (u8)(alpha << 3 | alpha >> 2);
            o->u = v[k].s * us;
            o->v = 1.0f - v[k].t * vs;
        }
        for (int k = 0; b->hold && k < p->count; ++k) {
            const Vtx *o = &verts[nv + k];
            if (o->u < -0.004f || o->u > 1.004f) b->hold &= (u8)~1u;
            if (o->v < -0.004f || o->v > 1.004f) b->hold &= (u8)~2u;
        }
        for (int k = 2; k < p->count; ++k) {
            indices[ni++] = (u16)nv;
            indices[ni++] = (u16)(nv + k - 1);
            indices[ni++] = (u16)(nv + k);
        }
        b->count = ni - b->first;
        nv += p->count;
    }
    GSPGPU_FlushDataCache(verts, (u32)nv * sizeof(Vtx));
    GSPGPU_FlushDataCache(indices, (u32)ni * 2);
    kinds |= (r16(io, 0x60) & 0x20) ? 0x100u : 0;
    kinds |= (r16(io, 0x60) & 0x4000) ? 0x200u : 0;
    kinds |= (r16(io, 0x60) & 0x80) ? 0x400u : 0;
    kinds |= (list->swap_params & 2) ? 0x800u : 0;
    if (kinds & ~seen) {
        seen |= kinds;
        kh_log("3D: neue Merkmale %03lx (1 Toon, 2 Schatten, 4 Nebelflaeche, 8 Draht, 10 zu viel, 100 Kanten, "
               "200 Hintergrundbild, 400 Nebel, 800 W-Puffer), DISP3DCNT %04x, %ld Flaechen, %d Stapel",
               kinds, r16(io, 0x60), list->npolys, nbatches);
    }
}

static void env_3d(u32 mode, int textured, int highlight, int light)
{
    C3D_TexEnv *env = C3D_GetTexEnv(0);
    int next = 1;
    C3D_TexEnvInit(env);
    if (mode == 2) {
        if (textured) {
            C3D_TexEnvSrc(env, C3D_RGB, GPU_TEXTURE0, GPU_TEXTURE1, 0);
            C3D_TexEnvSrc(env, C3D_Alpha, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
            C3D_TexEnvFunc(env, C3D_Both, GPU_MODULATE);
        } else {
            C3D_TexEnvSrc(env, C3D_RGB, GPU_TEXTURE1, 0, 0);
            C3D_TexEnvSrc(env, C3D_Alpha, GPU_PRIMARY_COLOR, 0, 0);
            C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
        }
        if (highlight) {
            env = C3D_GetTexEnv(1);
            C3D_TexEnvInit(env);
            C3D_TexEnvSrc(env, C3D_RGB, GPU_PREVIOUS, GPU_TEXTURE1, 0);
            C3D_TexEnvFunc(env, C3D_RGB, GPU_ADD);
            C3D_TexEnvSrc(env, C3D_Alpha, GPU_PREVIOUS, 0, 0);
            C3D_TexEnvFunc(env, C3D_Alpha, GPU_REPLACE);
            next = 2;
        }
    } else if (!textured) {
        C3D_TexEnvSrc(env, C3D_Both, GPU_PRIMARY_COLOR, 0, 0);
        C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
    } else if (mode == 1) {
        C3D_TexEnvSrc(env, C3D_RGB, GPU_TEXTURE0, GPU_PRIMARY_COLOR, GPU_TEXTURE0);
        C3D_TexEnvOpRgb(env, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_ALPHA);
        C3D_TexEnvFunc(env, C3D_RGB, GPU_INTERPOLATE);
        C3D_TexEnvSrc(env, C3D_Alpha, GPU_PRIMARY_COLOR, 0, 0);
        C3D_TexEnvFunc(env, C3D_Alpha, GPU_REPLACE);
    } else {
        C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
        C3D_TexEnvFunc(env, C3D_Both, GPU_MODULATE);
        if (light > 100) { /* c + k*c*(1-c): dunkle Maentel werden um k heller, helle Haut und weisser Stoff behalten ihre Zeichnung */
            const u32 k = (u32)(light > 200 ? 100 : light - 100) * 255 / 100;
            env = C3D_GetTexEnv(1);
            C3D_TexEnvInit(env);
            C3D_TexEnvColor(env, 0xff000000u | k << 16 | k << 8 | k);
            C3D_TexEnvSrc(env, C3D_RGB, GPU_PREVIOUS, GPU_CONSTANT, 0);
            C3D_TexEnvFunc(env, C3D_RGB, GPU_MODULATE);
            env = C3D_GetTexEnv(2);
            C3D_TexEnvInit(env);
            C3D_TexEnvBufUpdate(C3D_RGB, GPU_TEV_BUFFER_WRITE_CONFIG(1, 0, 0, 0)); /* Stufe 0 steht ab Stufe 2 bereit */
            C3D_TexEnvSrc(env, C3D_RGB, GPU_PREVIOUS, GPU_PREVIOUS_BUFFER, GPU_PREVIOUS_BUFFER);
            C3D_TexEnvOpRgb(env, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_ONE_MINUS_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR);
            C3D_TexEnvFunc(env, C3D_RGB, GPU_MULTIPLY_ADD);
            next = 3;
        }
    }
    env_reset(next);
}

/* Die Tiefe: -w (vorn) bis 0 (fern); im Speicher steht sie andersherum, 0 ist fern. Mit W-Puffer zaehlt nur w. */
static void set_depth(int wbuffer)
{
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_zmap, wbuffer ? 0 : 1.0f, wbuffer ? -0.5f : 0, 0, 0);
}

/* Schablone: Bits 0-5 Polygon-ID, Bit 6 halbdurchsichtig gezeichnet, Bit 7 Schattenmaske. */
static void draw_list(const KhdaysG3dList *list, const u8 *io)
{
    const u32 disp = r16(io, 0x60);
    const int wbuffer = (list->swap_params >> 1) & 1;
    const int cutoff = (disp & 4) ? (r16(io, 0x340) & 31) * 255 / 31 : 0;
    const float near_bias = 0x200 / 16777216.0f;
    int mask_run = 0, marker = 0, cut = 0;
    const GPU_TESTFUNC nearer = wbuffer ? GPU_LESS : GPU_GREATER, near_or_same = wbuffer ? GPU_LEQUAL : GPU_GEQUAL;
    const KhSkinDraw *bound = NULL;
    set_buffer(verts);
    set_depth(wbuffer);
    C3D_CullFace(GPU_CULL_NONE);
    C3D_AlphaTest(true, GPU_GREATER, cutoff);
    if (disp & 8) {
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA);
    } else {
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    }
    for (int i = 0; i < nbatches; ++i) {
        const Batch *b = &batches[i];
        const u32 attr = b->poly->attr, mode = attr >> 4 & 3, id = attr >> 24 & 63;
        const int equal = (attr & 0x4000) != 0, translucent = b->key & 1, mark = (b->key & 2) != 0;
        const GPU_TESTFUNC test = mark ? GPU_ALWAYS : equal ? near_or_same : nearer;
        const float bias = equal ? near_bias : 0;
        const void *const at = b->mesh != NULL ? b->mesh->indices : indices + b->first;
        const u32 format = b->tex >> 26 & 7;
        if (wbuffer) {
            C3D_DepthMap(false, 0.0f, 1.0f / 4096.0f); /* w ist im Shader durch 4096 geteilt */
        } else {
            C3D_DepthMap(true, -1.0f, bias);
        }
        if (b->mesh != bound) {
            bound = b->mesh;
            set_buffer(bound != NULL ? (const Vtx *)bound->verts : verts);
            /* Vorderseiten laufen gegen den Uhrzeiger; Bit 6 und 7: Rueck- und Vorderseiten zeichnen */
            C3D_CullFace(bound == NULL || (attr & 0xc0) == 0xc0 ? GPU_CULL_NONE : (attr & 0x80) ? GPU_CULL_BACK_CCW : GPU_CULL_FRONT_CCW);
        }
        if (bound != NULL && bound->shadow) { /* ein Bodenschatten: dunkel, an jedem Punkt nur einmal */
            C3D_TexEnv *const env = C3D_GetTexEnv(0);
            const u32 dark = attr >> 16 & 31;
            C3D_FVUnifSet(GPU_VERTEX_SHADER, u_drop, bound->drop[0], bound->drop[1], bound->drop[2], bound->drop[3]);
            C3D_FVUnifSet(GPU_VERTEX_SHADER, u_plane, bound->plane[0], bound->plane[1], bound->plane[2], bound->plane[3]);
            C3D_TexEnvInit(env);
            C3D_TexEnvColor(env, (dark * 255 / 31) << 24 | 0x140a08);
            C3D_TexEnvSrc(env, C3D_RGB, GPU_CONSTANT, 0, 0);
            C3D_TexEnvFunc(env, C3D_RGB, GPU_REPLACE);
            C3D_TexEnvSrc(env, C3D_Alpha, GPU_CONSTANT, b->image != NULL ? GPU_TEXTURE0 : GPU_CONSTANT, 0);
            C3D_TexEnvFunc(env, C3D_Alpha, b->image != NULL ? GPU_MODULATE : GPU_REPLACE);
            env_reset(1);
            if (b->image != NULL) C3D_TexBind(0, b->image);
            C3D_CullFace(GPU_CULL_NONE);
            C3D_AlphaTest(true, GPU_GREATER, (int)(dark * 255 / 62));
            C3D_StencilTest(true, GPU_NOTEQUAL, (int)(0x40 | id), 0x7f, 0x7f);
            C3D_StencilOp(GPU_STENCIL_KEEP, GPU_STENCIL_KEEP, GPU_STENCIL_REPLACE);
            C3D_DepthTest(true, near_or_same, GPU_WRITE_COLOR);
            C3D_DrawElements(GPU_TRIANGLES, b->count, C3D_UNSIGNED_SHORT, at);
            C3D_FVUnifSet(GPU_VERTEX_SHADER, u_drop, 0, 0, 0, 0);
            mask_run = 0;
            continue;
        }
        if (mark && !marker) {
            marker = 1;
        }
        env_3d(mode, b->image != NULL, disp & 2, b->mesh != NULL ? kh_video.figures : 0);
        cut = cutoff;
        if (kh_video.smooth && b->image != NULL && format != 1 && format != 6 && mode != 1) {
            /* ausgestanzte Texturen: der Rand liegt, wo die gemittelte Deckung die Haelfte ist */
            const int half = (int)(attr >> 16 & 31) * 127 / 31;
            cut = half > cutoff ? half : cutoff;
        }
        C3D_AlphaTest(true, GPU_GREATER, cut);
        if (b->image != NULL) {
            if (b->mesh == NULL && b->image->width != 0 && !(b->pltt & 0x80000000u)) {
                const u32 q = b->tex;
                C3D_TexSetWrap(b->image,
                               !(q >> 16 & 1) || (b->hold & 1) ? GPU_CLAMP_TO_EDGE : (q >> 18 & 1) ? GPU_MIRRORED_REPEAT : GPU_REPEAT,
                               !(q >> 17 & 1) || (b->hold & 2) ? GPU_CLAMP_TO_EDGE : (q >> 19 & 1) ? GPU_MIRRORED_REPEAT : GPU_REPEAT);
            }
            C3D_TexBind(0, b->image);
        }
        if (mode == 2) {
            C3D_TexBind(1, &tex_toon);
        }
        if (mode == 3 && id == 0) { /* Maske: wo die Rueckseite verdeckt ist */
            if (!mask_run) { /* alte Maske loeschen */
                C3D_AlphaTest(false, GPU_ALWAYS, 0);
                C3D_StencilTest(true, GPU_ALWAYS, 0, 0xff, 0x80);
                C3D_StencilOp(GPU_STENCIL_ZERO, GPU_STENCIL_ZERO, GPU_STENCIL_ZERO);
                C3D_DepthTest(true, GPU_ALWAYS, 0);
                quad(-32, 288, 0);
                set_buffer(verts);
                set_depth(wbuffer);
                bound = NULL;
                C3D_AlphaTest(true, GPU_GREATER, cut);
            }
            mask_run = 1;
            C3D_StencilTest(true, GPU_ALWAYS, 0x80, 0xff, 0x80);
            C3D_StencilOp(GPU_STENCIL_KEEP, GPU_STENCIL_REPLACE, GPU_STENCIL_KEEP);
            C3D_DepthTest(true, test, 0);
            C3D_DrawElements(GPU_TRIANGLES, b->count, C3D_UNSIGNED_SHORT, at);
            continue;
        }
        mask_run = 0;
        if (mode == 3) {
            /* nicht auf Flaechen mit derselben ID: dort die Maske zuerst entfernen */
            C3D_StencilTest(true, GPU_EQUAL, (int)id, 0x3f, 0x80);
            C3D_StencilOp(GPU_STENCIL_KEEP, GPU_STENCIL_ZERO, GPU_STENCIL_ZERO);
            C3D_DepthTest(true, GPU_ALWAYS, 0);
            C3D_DrawElements(GPU_TRIANGLES, b->count, C3D_UNSIGNED_SHORT, at);
            C3D_StencilTest(true, GPU_EQUAL, 0x80, 0x80, 0x80);
            C3D_StencilOp(GPU_STENCIL_KEEP, GPU_STENCIL_KEEP, GPU_STENCIL_ZERO);
            C3D_DepthTest(true, test, GPU_WRITE_COLOR);
            C3D_DrawElements(GPU_TRIANGLES, b->count, C3D_UNSIGNED_SHORT, at);
            continue;
        }
        if (!translucent) {
            C3D_StencilTest(true, GPU_ALWAYS, (int)id, 0xff, 0x7f);
            C3D_StencilOp(GPU_STENCIL_KEEP, GPU_STENCIL_KEEP, GPU_STENCIL_REPLACE);
            C3D_DepthTest(true, test, mark ? GPU_WRITE_COLOR : GPU_WRITE_ALL);
            C3D_DrawElements(GPU_TRIANGLES, b->count, C3D_UNSIGNED_SHORT, at);
            continue;
        }
        if (b->mesh != NULL && (b->key & 4) && !mark) {
            /* Haare, Ketten, Saeume aus KH2: erst was deckt, mit Tiefe, dann die weichen Raender dazu */
            C3D_StencilTest(true, GPU_ALWAYS, (int)id, 0xff, 0x7f);
            C3D_StencilOp(GPU_STENCIL_KEEP, GPU_STENCIL_KEEP, GPU_STENCIL_REPLACE);
            C3D_AlphaTest(true, GPU_GEQUAL, 200);
            C3D_DepthTest(true, test, GPU_WRITE_ALL);
            C3D_DrawElements(GPU_TRIANGLES, b->count, C3D_UNSIGNED_SHORT, at);
            C3D_AlphaTest(true, GPU_GREATER, 8);
            C3D_StencilTest(false, GPU_ALWAYS, 0, 0, 0);
            C3D_DepthTest(true, nearer, GPU_WRITE_COLOR);
            C3D_DrawElements(GPU_TRIANGLES, b->count, C3D_UNSIGNED_SHORT, at);
            continue;
        }
        if (!(attr & 0x800) && (b->key & 4) && (format == 1 || format == 6) && !mark) {
            /* die ganz deckenden Punkte einer halbdurchsichtigen Textur schreiben ihre Tiefe */
            C3D_StencilTest(true, GPU_ALWAYS, (int)id, 0xff, 0x7f);
            C3D_StencilOp(GPU_STENCIL_KEEP, GPU_STENCIL_KEEP, GPU_STENCIL_REPLACE);
            C3D_AlphaTest(true, GPU_GEQUAL, 254);
            C3D_DepthTest(true, test, GPU_WRITE_ALL);
            C3D_DrawElements(GPU_TRIANGLES, b->count, C3D_UNSIGNED_SHORT, at);
            C3D_AlphaTest(true, GPU_GREATER, cut);
        }
        /* dieselbe ID mischt an einem Punkt nur einmal */
        C3D_StencilTest(true, GPU_NOTEQUAL, (int)(0x40 | id), 0x7f, 0x7f);
        C3D_StencilOp(GPU_STENCIL_KEEP, GPU_STENCIL_KEEP, GPU_STENCIL_REPLACE);
        C3D_DepthTest(true, test, ((attr & 0x800) || b->mesh != NULL) && !mark ? GPU_WRITE_ALL : GPU_WRITE_COLOR);
        C3D_DrawElements(GPU_TRIANGLES, b->count, C3D_UNSIGNED_SHORT, at);
    }
    C3D_DepthMap(true, -1.0f, 0.0f);
    C3D_CullFace(GPU_CULL_NONE);
}

static void toon_table(const u8 *io)
{
    static u16 last[32];
    static int made;
    if (made && memcmp(last, io + 0x380, 64) == 0) {
        return;
    }
    made = 1;
    memcpy(last, io + 0x380, 64);
    for (u32 y = 0; y < 8; ++y) {
        for (u32 x = 0; x < 32; ++x) {
            ((u16 *)tex_toon.data)[(x & ~7u) * 8 + morton[y * 8 + (x & 7)]] = rgb5a1(last[x]) | 1u;
        }
    }
    C3D_TexFlush(&tex_toon);
}

/* --- Das Bild --------------------------------------------------------------------- */

static void upload(const void *from, C3D_Tex *to, int wide)
{
    GSPGPU_FlushDataCache(from, KHDAYS_SCREEN_W * KHDAYS_SCREEN_H * (wide ? 4 : 2));
    C3D_FrameSplit(GX_CMDLIST_FLUSH);
    C3D_SyncDisplayTransfer((u32 *)from, GX_BUFFER_DIM(256, 192), to->data, GX_BUFFER_DIM(256, 192),
                            GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(1) | GX_TRANSFER_RAW_COPY(0) |
                                GX_TRANSFER_IN_FORMAT(wide ? GX_TRANSFER_FMT_RGBA8 : GX_TRANSFER_FMT_RGB5A1) |
                                GX_TRANSFER_OUT_FORMAT(wide ? GX_TRANSFER_FMT_RGBA8 : GX_TRANSFER_FMT_RGB5A1) |
                                GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
}

/* Neben den 256 Spalten des DS: die Farbe, die am Rand der Ebene vorherrscht (Abblenden, Verdunkeln, weisse Titelbilder). */
static u32 edge_colour(const void *layer, int wide)
{
    u32 best = 0, votes = 0, same = 0;
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < 2 * KHDAYS_SCREEN_H; ++i) {
            const int at = (i >> 1) * KHDAYS_SCREEN_W + (i & 1) * (KHDAYS_SCREEN_W - 1);
            const u32 c = wide ? ((const u32 *)layer)[at] : ((const u16 *)layer)[at];
            if (pass) {
                same += c == best;
            } else if (votes == 0) {
                best = c;
                votes = 1;
            } else {
                votes += c == best ? 1u : ~0u;
            }
        }
    }
    if (same < KHDAYS_SCREEN_H) {
        return wide ? 0 : 1; /* nichts herrscht vor: 3D unveraendert, sonst schwarz */
    }
    return best;
}

static u32 from5551(u32 c)
{
    const u32 r = c >> 11 & 31, g = c >> 6 & 31, b = c >> 1 & 31;
    return (r << 3 | r >> 2) << 24 | (g << 3 | g >> 2) << 16 | (b << 3 | b >> 2) << 8 | 0xffu;
}

static void sides(u32 rgba)
{
    env_one(GPU_PRIMARY_COLOR);
    quad(-32, 0, rgba);
    quad(256, 288, rgba);
}

void kh_gpu_triangles(C3D_Tex *tex, int blend, const KhVtx *v, int first, int count)
{
    C3D_TexEnv *env = C3D_GetTexEnv(0);
    state_2d(2);
    if (blend != 0) {
        C3D_AlphaBlend(blend == 1 ? GPU_BLEND_ADD : GPU_BLEND_REVERSE_SUBTRACT, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE, GPU_ZERO, GPU_ONE);
    }
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
    C3D_TexEnvFunc(env, C3D_Both, GPU_MODULATE);
    C3D_TexEnvScale(env, C3D_Both, GPU_TEVSCALE_2);
    env_reset(1);
    C3D_TexBind(0, tex);
    set_buffer(v);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_zmap, 0, -0.5f, 0, 0);
    C3D_DrawArrays(GPU_TRIANGLES, first, count);
}

static int title;
#include "title.h"

static int mix_ready;
static void screen(C3D_RenderTarget *to, int bottom, const KhLayers *l, C3D_Tex *back, const KhdaysG3dList *list,
                   const u8 *io, const KhHud *hud)
{
    const float wide = bottom ? 320.0f : 400.0f, left = bottom ? 0.0f : 40.0f;
    const u32 factor = (l->result.bright & 31) > 16 ? 16 : l->result.bright & 31, how = l->result.bright >> 14;
    const u32 cd = r16(io, 0x354) & 0x7fff;
    static u32 side_back[2], side_front;
    const u32 far = cd * 0x200 + (cd + 1) / 0x8000 * 0x1ff;
    const int which = bottom, widened = !bottom && l->result.has3d && list != NULL && list->widen > 1.0f;
    const float x0 = bottom ? 0 : -32, x1 = bottom ? 256 : 288;
    const int sy = !bottom && aa_now >= 2 ? 2 : 1, sx = !bottom && aa_now >= 1 ? 2 : 1;
    if (l->fresh) {
        side_back[which] = l->result.movie ? 0x000000ffu : from5551(edge_colour(l->back, 0));
        if (l->result.has3d) side_front = edge_colour(l->front, 1);
    }
    C3D_FrameSplit(GX_CMDLIST_FLUSH); /* C3D_FrameEnd leert den Cache nicht mehr fuer uns */
    C3D_RenderTargetClear(to, C3D_CLEAR_ALL, 0x000000ff,
                          l->result.has3d ? (list != NULL && (list->swap_params & 2) ? far : 0xffffff - far) | (u32)(io[0x353] & 63) << 24 : 0);
    C3D_FrameDrawOn(to);
    fill = !bottom && title && kh_video.wide;
    set_map(left, 320, wide, 240);
    if (bottom && title && kh_title_loaded()) { /* unten liegen nur noch die Knoepfe des Spiels ueber dem Bild */
        kh_title_draw(1);
        state_2d(2);
    } else {
        state_2d(0);
    }
    env_one(GPU_TEXTURE0);
    C3D_TexBind(0, back);
    quad(0, 256, 0xffffffff);
    if (!bottom && kh_video.wide && !fill) {
        sides(side_back[which]);
    }
    if (l->result.has3d) {
        const u32 clear = (u32)r16(io, 0x350) | (u32)r16(io, 0x352) << 16;
        const u32 alpha = clear >> 16 & 31;
        C3D_SetScissor(GPU_SCISSOR_NORMAL, 0, bottom || widened || fill ? 0 : 40 * (u32)sx, 240 * (u32)sy, bottom ? 320 : (widened || fill ? 400 : 360) * (u32)sx);
        if (hud != NULL) kh_hud_back(hud); /* vor der Verschiebung: die gilt nur dem 3D */
        if (l->result.hofs3d != 0) {
            set_map(left - (float)l->result.hofs3d * 1.25f, 320, wide, 240);
        }
        if (alpha != 0 && (hud == NULL || !hud->menu)) {
            state_2d(2);
            env_one(GPU_PRIMARY_COLOR);
            quad(x0, x1, rgba8(clear, alpha << 3 | alpha >> 2));
        }
        if (list != NULL && nbatches > 0) {
            draw_list(list, io);
        }
        set_map(left, 320, wide, 240);
        C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
        if (hud != NULL) kh_hud_draw(hud, l->label, l->fresh);
        state_2d(1);
        env_one(GPU_TEXTURE0);
        C3D_TexBind(0, &tex_front);
        quad(0, 256, 0xffffffff);
        if (widened && !fill) {
            sides(side_front);
        }
    }
    if (fill) kh_title_draw(0);
    kh_text_draw(l->front == NULL);
    if (factor != 0 && (how == 1 || how == 2)) {
        state_2d(2);
        env_one(GPU_PRIMARY_COLOR);
        quad(bottom || !kh_video.wide ? 0 : -32, bottom || !kh_video.wide ? 256 : 288, (how == 1 ? 0xffffff00u : 0u) | factor * 255 / 16);
    }
    if (kh_fade_in > 0) { /* nach einem Film */
        state_2d(2);
        env_one(GPU_PRIMARY_COLOR);
        quad(bottom || !kh_video.wide ? 0 : -32, bottom || !kh_video.wide ? 256 : 288, (u32)(kh_fade_in > 16 ? 16 : kh_fade_in) * 255 / 16);
    }
    if (bottom) kh_hud_fps();
}

static int make_target(int bottom)
{
    const int aa = bottom ? 0 : aa_now;
    if (target[bottom] != NULL) {
        if (!bottom) mix_ready = 0;
        C3D_RenderTargetDelete(target[bottom]);
    }
    target[bottom] = C3D_RenderTargetCreate(aa >= 2 ? 480 : 240, bottom ? 320 : aa >= 1 ? 800 : 400, GPU_RB_RGBA8,
                                            GPU_RB_DEPTH24_STENCIL8);
    if (target[bottom] == NULL) {
        return 0;
    }
    C3D_RenderTargetSetOutput(target[bottom], bottom ? GFX_BOTTOM : GFX_TOP, GFX_LEFT,
                              TRANSFER | GX_TRANSFER_SCALING(aa >= 2 ? GX_TRANSFER_SCALE_X : GX_TRANSFER_SCALE_NO));
    if (!bottom) gfxSetWide(aa >= 1);
    return 1;
}

/* Kommt der Grafikchip mit der Kantenglaettung nicht nach, eine Stufe zurueck. missed: Bilder, fuer die er nicht frei war */
static int missed;

/* Bei 30 neuen Bildern je Sekunde darf der Grafikchip laenger als 1/60 s brauchen. Damit ein Bild dann nicht mal nach einem, mal
 * nach zwei Bildwechseln erscheint (das ruckelt), wartet ein frueh fertiges, bis es immer nach zweien dran ist. */
extern void __real_gfxScreenSwapBuffers(gfxScreen_t screen, bool stereo);
static volatile int waiting;
static int pace;
static volatile u32 begun_at;
static float usual;

void __wrap_gfxScreenSwapBuffers(gfxScreen_t which, bool stereo)
{
    if (which == GFX_TOP && pace && C3D_FrameCounter(0) == begun_at) waiting = 1;
    else __real_gfxScreenSwapBuffers(which, stereo);
}

/* 1: das wartende Bild ist jetzt dran, in diesem Bildwechsel nichts Neues zeichnen */
int kh_gpu_release(void)
{
    if (!waiting || (pace && C3D_FrameCounter(0) == begun_at)) return 0;
    waiting = 0;
    __real_gfxScreenSwapBuffers(GFX_TOP, false);
    return 1;
}

/* vor einem Wechsel der Bildbreite: ein wartendes Bild noch mit der alten zeigen, sonst waere es einen Augenblick gestreckt */
static void settle_picture(void)
{
    pace = 0;
    if (kh_gpu_release()) gspWaitForVBlank();
}

static void steady(int on)
{
    const float took = C3D_GetDrawingTime();
    usual += (took - usual) / 16.0f;
    pace = on && usual > (pace ? 10.5f : 12.0f);
    begun_at = C3D_FrameCounter(0);
}

/* playing: man spielt gerade selbst. Im Kampf hoechstens Stufe 1 und schnelles Nachgeben, die Zeit gehoert dem Tempo; Stufe 2
 * bekommen Szenen und ruhige Raeume, in denen der Grafikchip Luft hat. */
extern int kh2_battle(void);
static void watch_speed(int playing)
{
    static float sum;
    static int n, calm, patience = 2, settle;
    static u32 scene;
    const u32 now = ((const volatile u32 *)KHDAYS_W(0x0204bda8u))[2];
    const int fight = playing && kh2_battle(), most = fight && kh_video.aa > 1 ? 1 : kh_video.aa;
    const int soon = fight && aa_now > 0 && n >= 29 && (missed > 5 || sum / (float)n > 23.0f); /* nach einer halben Sekunde */
    int to = aa_now;
    if (now != scene) { /* neue Szene: mit Stufe 1 anfangen, das Laden nicht mitmessen */
        scene = now;
        settle = 60;
        patience = 2;
        calm = 0;
    }
    if (settle > 0) {
        --settle;
        sum = 0;
        n = missed = 0;
        if (aa_now <= 1) return;
        to = 1;
        goto change;
    }
    sum += C3D_GetDrawingTime();
    if (++n < 90 && !(aa_now > most && n >= 10) && !soon) {
        return;
    }
    calm = sum / (float)n < (aa_now == 0 ? 9.0f : playing ? 6.5f : 7.5f) && missed == 0 ? calm + 1 : 0;
    if (aa_now > most) {
        to = most;
    } else if (playing && (soon || missed > 9 || sum / (float)n > (aa_now > 1 ? 15.5f : 22.0f)) && aa_now > 0) { /* im Kampf geht das Tempo vor: jedes zehnte Bild zu spaet ist als Ruckeln zu sehen */
        --to;
        patience = patience < 16 ? patience * 2 : patience;
    } else if (missed > 30 && aa_now > (sum / (float)n > 20.0f ? 0 : 1)) { /* 3D kommt nur jedes zweite Bild: so lange darf es dauern */
        --to;
        patience = patience < 64 ? patience * 2 : patience; /* nicht hin und her schalten */
    } else if (calm >= patience && aa_now < most) {
        ++to;
    }
change:
    if (to != aa_now) {
        calm = 0;
        aa_now = to;
        kh_log("Grafik: %.1f ms je Bild, %d zu spaet: Kantenglaettung jetzt Stufe %d", n ? sum / (float)n : 0.0f, missed, aa_now);
        C3D_FrameBegin(0);
        C3D_FrameEnd(0);
        settle_picture();
        if (!make_target(0) && (aa_now = 0, kh_video.aa = 0, !make_target(0))) {
            kh_fatal("Kein Speicher fuer das Bild");
        }
    }
    sum = 0;
    n = 0;
    missed = 0;
}

/* --- Ueberblenden ------------------------------------------------------------------------------ */

int kh_mix, kh_mix_grab;
float kh_mix_keep = 1;
static C3D_Tex mix_tex;
static KhVtx *mix_verts;
static int mix_ready; /* mix_tex haelt ein Bild in der jetzigen Aufloesung */

static void mix_take(void)
{
    const u32 w = target[0]->frameBuf.width, h = target[0]->frameBuf.height;
    const u32 tw = w > 256 ? 512 : 256, th = h > 512 ? 1024 : 512;
    if (mix_tex.data != NULL && (mix_tex.width != tw || mix_tex.height != th)) {
        C3D_TexDelete(&mix_tex);
        memset(&mix_tex, 0, sizeof(mix_tex));
    }
    if (mix_tex.data == NULL && !C3D_TexInit(&mix_tex, (u16)tw, (u16)th, GPU_RGBA8)) {
        memset(&mix_tex, 0, sizeof(mix_tex));
        mix_ready = 0;
        return;
    }
    if (mix_verts == NULL && (mix_verts = linearAlloc(6 * sizeof(KhVtx))) == NULL) return;
    C3D_FrameSplit(GX_CMDLIST_FLUSH);
    /* beide gekachelt; eine Zeile sind hier acht Bildzeilen, die Textur ist breiter als das Bild */
    C3D_SyncTextureCopy(target[0]->frameBuf.colorBuf, GX_BUFFER_DIM(w * 32 >> 4, 0), mix_tex.data, GX_BUFFER_DIM(w * 32 >> 4, (tw - w) * 32 >> 4),
                        w * h * 4, GX_TRANSFER_RAW_COPY(1));
    mix_ready = 1;
}

static void mix_draw(void)
{
    static const u8 order[6] = {0, 1, 2, 2, 1, 3};
    const int alpha = (int)(kh_mix_keep * 255 + 0.5f);
    if (!mix_ready || alpha <= 0) return;
    for (int k = 0; k < 6; ++k) { /* liegt gedreht wie ask_tex */
        const int right = order[k] & 1, down = order[k] >> 1;
        mix_verts[k] = (KhVtx){right ? 288 : -32, down ? 192 : 0, 0, 1, {255, 255, 255, (u8)alpha},
                               down ? 0 : 240.0f / 256.0f, right ? 1.0f - 400.0f / 512.0f : 1.0f};
    }
    GSPGPU_FlushDataCache(mix_verts, 6 * sizeof(KhVtx));
    state_2d(2);
    C3D_TexEnv *env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_RGB, GPU_TEXTURE0, 0, 0);
    C3D_TexEnvSrc(env, C3D_Alpha, GPU_PRIMARY_COLOR, 0, 0);
    C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
    env_reset(1);
    C3D_TexBind(0, &mix_tex);
    set_map(40, 320, 400, 240);
    set_buffer(mix_verts);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_zmap, 0, -0.5f, 0, 0);
    C3D_DrawArrays(GPU_TRIANGLES, 0, 6);
}

int kh_gpu_present(const KhLayers *a, const KhLayers *b, const KhHud *hud, int a_upper, const KhdaysG3dList *list, const uint8_t *io,
                   const KhdaysVramPages *vram, uint32_t generation, int draw_a, int draw_b)
{
    if (!C3D_FrameBegin(C3D_FRAME_NONBLOCK)) {
        ++missed;
        return 0;
    }
    gfxSetWide(aa_now >= 1); /* ein Film stellt es ab */
    steady(hud != NULL && !hud->menu && !hud->over && list != NULL && a->result.has3d);
    title = hud->title;
    kh_fps_hide = title;
    ++frame_no;
    nquads = 0;
    nbatches = 0;
    if (draw_a && a->result.has3d && list != NULL) {
        const u64 began = svcGetSystemTick();
        kh_skin_wait(list->skins);
        toon_table(io);
        prepare_list(list, io, vram, generation);
        kh_prepare_ticks += svcGetSystemTick() - began;
    }
    if (a->fresh) upload(a->back, &tex_back[0], 0);
    if (b->fresh) upload(b->back, &tex_back[1], 0);
    if (a->fresh && a->result.has3d) {
        upload(a->front, &tex_front, 1);
    }
    if (kh_mix_grab) { /* noch steht das vorige Bild im Ziel */
        mix_take();
        kh_mix_grab = 0;
    }
    if (draw_a) screen(target[a_upper ? 0 : 1], !a_upper, a, &tex_back[0], list, io, hud);
    if (kh_mix && a_upper && draw_a) {
        fill = 0;
        mix_draw();
        if (kh_mix_keep < 1) mix_take();
        kh_mix_keep = 1;
    }
    if (draw_b) screen(target[a_upper ? 1 : 0], a_upper, b, &tex_back[1], NULL, io, NULL);
    fill = 0;
    GSPGPU_FlushDataCache(quads, (u32)nquads * sizeof(Vtx));
    C3D_FrameEnd(GX_CMDLIST_FLUSH); /* ohne das Zeichen leert citro3d den Cache des ganzen Spiels */
    watch_speed(hud != NULL && hud->deck != 0);
    return 1;
}

static C3D_Tex ask_tex;
static KhVtx *ask_verts;

u8 kh_ask_tint[3] = {66, 50, 104}; /* gedimmt und violett wie die Pause in KH2; das Speichermenue gruen */
int kh_gpu_ask_begin(const uint16_t *picture)
{
    static const u8 order[6] = {0, 1, 2, 2, 1, 3};
    u16 *t;
    if (!C3D_TexInit(&ask_tex, 256, 512, GPU_RGB565)) return 0;
    ask_verts = linearAlloc(6 * sizeof(KhVtx));
    if (ask_verts == NULL) {
        C3D_TexDelete(&ask_tex);
        return 0;
    }
    memset(ask_tex.data, 0, ask_tex.size);
    t = ask_tex.data;
    for (u32 y = 0; y < 400; ++y) {
        for (u32 x = 0; x < 240; ++x) {
            t[(y & ~7u) * 256 + (x & ~7u) * 8 + ((x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3)] =
                picture[y * 240 + x];
        }
    }
    C3D_TexFlush(&ask_tex);
    for (int k = 0; k < 6; ++k) { /* liegt gedreht: u laeuft von unten nach oben, v von links nach rechts */
        const int right = order[k] & 1, down = order[k] >> 1;
        KhVtx *v = &ask_verts[k];
        v->x = right ? 288 : -32;
        v->y = down ? 192 : 0;
        v->z = 0;
        v->w = 1;
        v->rgba[0] = kh_ask_tint[0];
        v->rgba[1] = kh_ask_tint[1];
        v->rgba[2] = kh_ask_tint[2];
        v->rgba[3] = 128;
        v->u = down ? 0 : 240.0f / 256.0f;
        v->v = right ? 1.0f - 400.0f / 512.0f : 1.0f;
    }
    GSPGPU_FlushDataCache(ask_verts, 6 * sizeof(KhVtx));
    return 1;
}

void kh_gpu_ask(const KhHud *h)
{
    C3D_FrameBegin(0);
    pace = 0;
    kh_gpu_release();
    gfxSetWide(aa_now >= 1);
    C3D_RenderTargetClear(target[0], C3D_CLEAR_ALL, 0x000000ff, 0);
    C3D_FrameDrawOn(target[0]);
    set_map(40, 320, 400, 240);
    kh_gpu_triangles(&ask_tex, 0, ask_verts, 0, 6);
    kh_hud_back(h);
    kh_hud_draw(h, NULL, 0);
    C3D_FrameEnd(GX_CMDLIST_FLUSH);
}

void kh_gpu_ask_end(void)
{
    C3D_FrameBegin(0); /* wartet, bis der Grafikchip fertig ist */
    C3D_FrameEnd(0);
    gspWaitForVBlank();
    C3D_TexDelete(&ask_tex);
    linearFree(ask_verts);
}

float kh_gpu_time(void) { return C3D_GetDrawingTime(); }

const uint16_t *kh_gpu_read(int bottom)
{
    const gfxScreen_t which = bottom ? GFX_BOTTOM : GFX_TOP;
    const void *p;
    C3D_FrameBegin(0); /* wartet, bis das letzte Bild auf dem Schirm liegt */
    C3D_FrameEnd(0);
    pace = 0;
    if (kh_gpu_release()) gspWaitForVBlank();
    gfxSetDoubleBuffering(which, false); /* so liefert libctru den gezeigten Puffer */
    p = gfxGetFramebuffer(which, GFX_LEFT, NULL, NULL);
    gfxSetDoubleBuffering(which, true);
    if (!bottom && gfxIsWide()) { /* je zwei Spalten zusammen */
        static uint16_t half[240 * 400];
        const uint16_t *const from = p;
        GSPGPU_InvalidateDataCache(p, 240 * 800 * 2);
        for (int x = 0; x < 400; ++x) {
            for (int y = 0; y < 240; ++y) {
                const u32 a = from[2 * x * 240 + y], b = from[(2 * x + 1) * 240 + y];
                half[x * 240 + y] = (uint16_t)((a & b) + (((a ^ b) & 0xf7deu) >> 1));
            }
        }
        return half;
    }
    GSPGPU_InvalidateDataCache(p, 240 * (bottom ? 320 : 400) * 2);
    return p;
}

/* im Bildspeicher liest der Grafikchip schneller */
static int layer_tex(C3D_Tex *t, GPU_TEXCOLOR format)
{
    return C3D_TexInitVRAM(t, 256, 256, format) || C3D_TexInit(t, 256, 256, format);
}

int kh_gpu_init(void)
{
    C3D_AttrInfo *attr;
    for (u32 i = 0; i < 64; ++i) {
        const u32 x = i & 7, y = i >> 3;
        morton[i] = (u8)((x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3);
    }
    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 4)) {
        return 0;
    }
    aa_now = kh_video.aa > 1 ? 1 : kh_video.aa; /* mehr erst, wenn Zeit dafuer ist */
    while (!make_target(0)) {
        if (--aa_now < 0) {
            return 0;
        }
    }
    if (!make_target(1)) {
        return 0;
    }
    kh_log("Grafik: Breitbild %s, weiche Texturen %s, Kantenglaettung Stufe %d", kh_video.wide ? "an" : "aus",
           kh_video.smooth ? "an" : "aus", aa_now);
    dvlb = DVLB_ParseFile((u32 *)kh_shbin, kh_shbin_size);
    shaderProgramInit(&program);
    shaderProgramSetVsh(&program, &dvlb->DVLE[0]);
    C3D_BindProgram(&program);
    u_map = shaderInstanceGetUniformLocation(program.vertexShader, "map");
    u_zmap = shaderInstanceGetUniformLocation(program.vertexShader, "zmap");
    u_drop = shaderInstanceGetUniformLocation(program.vertexShader, "drop");
    u_plane = shaderInstanceGetUniformLocation(program.vertexShader, "plane");
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_drop, 0, 0, 0, 0);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_plane, 0, 0, 0, 0);
    attr = C3D_GetAttrInfo();
    AttrInfo_Init(attr);
    AttrInfo_AddLoader(attr, 0, GPU_FLOAT, 4);
    AttrInfo_AddLoader(attr, 1, GPU_UNSIGNED_BYTE, 4);
    AttrInfo_AddLoader(attr, 2, GPU_FLOAT, 2);
    verts = linearAlloc(MAX_VERTS * sizeof(Vtx));
    indices = linearAlloc(MAX_INDICES * 2);
    quads = linearAlloc(QUAD_VERTS * sizeof(Vtx));
    scratch = linearAlloc(SCRATCH);
    if (verts == NULL || indices == NULL || quads == NULL || scratch == NULL ||
        !layer_tex(&tex_back[0], GPU_RGBA5551) || !layer_tex(&tex_back[1], GPU_RGBA5551) ||
        !layer_tex(&tex_front, GPU_RGBA8) || !C3D_TexInit(&tex_toon, 32, 8, GPU_RGBA5551)) {
        return 0;
    }
    C3D_TexSetFilter(&tex_back[0], GPU_LINEAR, GPU_LINEAR);
    C3D_TexSetFilter(&tex_back[1], GPU_LINEAR, GPU_LINEAR);
    C3D_TexSetFilter(&tex_front, GPU_LINEAR, GPU_LINEAR);
    C3D_TexSetFilter(&tex_toon, GPU_NEAREST, GPU_NEAREST);
    C3D_TexSetWrap(&tex_toon, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    C3D_CullFace(GPU_CULL_NONE);
    return 1;
}
