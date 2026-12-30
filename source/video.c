/* HD-Filme statt der des Spiels: sdmc:/3ds/khdays/video/<Nummer>.khv (tools/video_pack.py, aus der eigenen Disc).
 * JPEG-Bilder und ADPCM-Ton; ein Faden liest und dekodiert voraus, der Spielfaden zeigt die faelligen Bilder.
 * Danach meldet Ov024_TickStreamSlots dem Spiel das Filmende, seine Szene laeuft normal weiter. START bricht ab. */
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "kh3ds.h"

enum { W = 400, H = 224, TOP = (240 - H) / 2, AHEAD = 4, SOUNDS = 16, BLOCK = 2048, SAMPLES = BLOCK - 7, MOST = 128 * 1024 };

typedef struct MobiClipOpenRequest { const char *stream[3]; void *frame_ready; } MobiClipOpenRequest;
extern int __real_Ov024_MobiClip_OpenStreams(MobiClipOpenRequest *r);
extern unsigned __real_Ov024_TickStreamSlots(void);
extern void *NNSi_FndGetCurrentRootHeap(void);
extern char *data_ov024_02093a20[2]; /* START gedrueckt, Spieler */
extern void kh_clock_skip(u64 ticks);
extern u64 kh_away_ticks; /* hinter dem HOME-Menue, hat leave.c der Uhr schon abgezogen */
extern int kh_app_running(void);
extern u32 kh_test_step;
int kh_hd_videos = 1, kh_subtitles = 1;
static int movie_over;
#ifdef KH_FADE_TEST /* Test: Blenden auch im Schrittbetrieb */
#define FADES 1
#else
#define FADES (kh_test_step == 0)
#endif

extern int kh_ask_skip(void); /* ask.c */
extern u32 kh_input_held(void), kh_input_extra;
extern int kh_input_films, kh_display_again;

/* --- JPEG (Baseline, 4:2:0, ganze MCUs) ------------------------------------------------------------ */

typedef struct { u8 fast_len[512], fast_sym[512], syms[256]; int last[18], shift[17]; } Huff;
static Huff huff[2][2];
static u16 quant[4][64];
static u8 luma[H][W], chroma[2][H / 2][W / 2];
static const u8 zigzag[64] = {0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20,
    13, 6, 7, 14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46,
    53, 60, 61, 54, 47, 55, 62, 63};
static const u8 *in, *in_end;
static u32 bits;
static int have;

static void fill(void)
{
    while (have <= 24) {
        u32 b = 0;
        if (in < in_end) {
            b = *in++;
            if (b == 0xff) {
                if (in < in_end && *in == 0) ++in;
                else { b = 0; in = in_end; }
            }
        }
        bits |= b << (24 - have);
        have += 8;
    }
}

static void make_huff(Huff *h, const u8 *counts, const u8 *syms)
{
    int code = 0, k = 0;
    memset(h->fast_len, 0, sizeof(h->fast_len));
    for (int n = 1; n <= 16; ++n) {
        h->shift[n] = k - code;
        for (int i = 0; i < counts[n - 1] && k < 256; ++i, ++k, ++code) {
            h->syms[k] = syms[k];
            if (n <= 9) {
                const int at = (code << (9 - n)) & 511;
                memset(h->fast_len + at, n, 1u << (9 - n));
                memset(h->fast_sym + at, syms[k], 1u << (9 - n));
            }
        }
        h->last[n] = code << (16 - n); /* linksbuendig: erster Code, der nicht mehr zu n Bit gehoert */
        code <<= 1;
    }
    h->last[17] = 0x7fffffff;
}

static inline int symbol(const Huff *h)
{
    int n;
    fill();
    n = h->fast_len[bits >> 23];
    if (n != 0) {
        const int s = h->fast_sym[bits >> 23];
        bits <<= n;
        have -= n;
        return s;
    }
    for (n = 10; n <= 16 && (int)(bits >> 16) >= h->last[n]; ++n) {}
    if (n > 16) return 0;
    const int at = (int)(bits >> (32 - n)) + h->shift[n];
    bits <<= n;
    have -= n;
    return h->syms[at & 255];
}

static inline int value(int n)
{
    int v;
    if (n == 0) return 0;
    fill();
    v = (int)(bits >> (32 - n));
    bits <<= n;
    have -= n;
    return v < 1 << (n - 1) ? v - (1 << n) + 1 : v;
}

static inline u8 clamp(int v) { return (u32)v > 255 ? (v < 0 ? 0 : 255) : (u8)v; }

#define F(x) ((int)((x) * 4096 + 0.5))
#define IDCT(s0, s1, s2, s3, s4, s5, s6, s7) \
    int t0, t1, t2, t3, p1, p2, p3, p4, p5, x0, x1, x2, x3; \
    p2 = s2; p3 = s6; p1 = (p2 + p3) * F(0.5411961f); t2 = p1 - p3 * F(1.847759065f); t3 = p1 + p2 * F(0.765366865f); \
    t0 = (s0 + s4) * 4096; t1 = (s0 - s4) * 4096; \
    x0 = t0 + t3; x3 = t0 - t3; x1 = t1 + t2; x2 = t1 - t2; \
    t0 = s7; t1 = s5; t2 = s3; t3 = s1; p3 = t0 + t2; p4 = t1 + t3; p1 = t0 + t3; p2 = t1 + t2; \
    p5 = (p3 + p4) * F(1.175875602f); t0 *= F(0.298631336f); t1 *= F(2.053119869f); t2 *= F(3.072711026f); \
    t3 *= F(1.501321110f); p1 = p5 - p1 * F(0.899976223f); p2 = p5 - p2 * F(2.562915447f); p3 *= -F(1.961570560f); \
    p4 *= -F(0.390180644f); t3 += p1 + p4; t2 += p2 + p3; t1 += p2 + p4; t0 += p1 + p3;

static void idct(const s16 *d, u8 *out, int pitch)
{
    int v[64];
    for (int i = 0; i < 8; ++i, ++d) {
        int *o = v + i;
        if ((d[8] | d[16] | d[24] | d[32] | d[40] | d[48] | d[56]) == 0) {
            const int dc = d[0] * 4;
            for (int k = 0; k < 64; k += 8) o[k] = dc;
            continue;
        }
        IDCT(d[0], d[8], d[16], d[24], d[32], d[40], d[48], d[56])
        x0 += 512; x1 += 512; x2 += 512; x3 += 512;
        o[0] = (x0 + t3) >> 10; o[56] = (x0 - t3) >> 10; o[8] = (x1 + t2) >> 10; o[48] = (x1 - t2) >> 10;
        o[16] = (x2 + t1) >> 10; o[40] = (x2 - t1) >> 10; o[24] = (x3 + t0) >> 10; o[32] = (x3 - t0) >> 10;
    }
    for (int i = 0; i < 64; i += 8, out += pitch) {
        const int *s = v + i;
        IDCT(s[0], s[1], s[2], s[3], s[4], s[5], s[6], s[7])
        const int round = 65536 + (128 << 17);
        x0 += round; x1 += round; x2 += round; x3 += round;
        out[0] = clamp((x0 + t3) >> 17); out[7] = clamp((x0 - t3) >> 17); out[1] = clamp((x1 + t2) >> 17);
        out[6] = clamp((x1 - t2) >> 17); out[2] = clamp((x2 + t1) >> 17); out[5] = clamp((x2 - t1) >> 17);
        out[3] = clamp((x3 + t0) >> 17); out[4] = clamp((x3 - t0) >> 17);
    }
}

static void block(int table, const u16 *q, int *dc, u8 *out, int pitch)
{
    s16 d[64];
    int k = 1, any = 0;
    memset(d, 0, sizeof(d));
    *dc += value(symbol(&huff[0][table]) & 15);
    d[0] = (s16)(*dc * q[0]);
    while (k < 64) {
        const int rs = symbol(&huff[1][table]), n = rs & 15;
        if (n == 0) {
            if (rs != 0xf0) break;
            k += 16;
            continue;
        }
        k += rs >> 4;
        if (k > 63) break;
        d[zigzag[k]] = (s16)(value(n) * q[k]);
        ++k;
        any = 1;
    }
    if (!any) {
        const int flat = clamp(((d[0] + 4) >> 3) + 128);
        for (int y = 0; y < 8; ++y, out += pitch) memset(out, flat, 8);
        return;
    }
    idct(d, out, pitch);
}

/* 1 bei Erfolg; das Bild steht dann in luma und chroma */
static int jpeg(const u8 *p, const u8 *end)
{
    int tq[3] = {0, 1, 1}, td[3] = {0, 1, 1}, ta[3] = {0, 1, 1}, dc[3] = {0, 0, 0};
    if (end - p < 4 || p[0] != 0xff || p[1] != 0xd8) return 0;
    for (p += 2;;) {
        const u8 *seg = p + 4, *next;
        if (end - p < 4 || p[0] != 0xff) return 0;
        const int kind = p[1];
        next = p + 2 + (p[2] << 8 | p[3]);
        if (next > end) return 0;
        if (kind == 0xdb) {
            while (seg + 65 <= next) {
                u16 *q = quant[*seg & 3];
                if (*seg++ >> 4) return 0;
                for (int i = 0; i < 64; ++i) q[i] = *seg++;
            }
        } else if (kind == 0xc4) {
            while (seg + 17 <= next) {
                int n = 0;
                Huff *h = &huff[seg[0] >> 4 & 1][seg[0] & 1];
                for (int i = 1; i <= 16; ++i) n += seg[i];
                if (n > 256 || seg + 17 + n > next) return 0;
                make_huff(h, seg + 1, seg + 17);
                seg += 17 + n;
            }
        } else if (kind == 0xc0) {
            if (next - seg < 15 || (seg[1] << 8 | seg[2]) != H || (seg[3] << 8 | seg[4]) != W || seg[5] != 3 || seg[7] != 0x22 ||
                seg[10] != 0x11 || seg[13] != 0x11) return 0;
            for (int c = 0; c < 3; ++c) tq[c] = seg[8 + 3 * c] & 3;
        } else if (kind == 0xda) {
            if (next - seg < 7) return 0;
            for (int c = 0; c < 3; ++c) {
                td[c] = seg[2 + 2 * c] >> 4 & 1;
                ta[c] = seg[2 + 2 * c] & 1;
            }
            p = next;
            break;
        } else if (kind > 0xc0 && kind < 0xd0 && kind != 0xc8 && kind != 0xcc) {
            return 0; /* nicht Baseline */
        }
        p = next;
    }
    if (td[0] != ta[0] || td[1] != ta[1] || td[2] != ta[2]) return 0; /* ffmpeg nimmt je Farbe gleiche Nummern */
    in = p;
    in_end = end;
    bits = 0;
    have = 0;
    for (int y = 0; y < H; y += 16) {
        for (int x = 0; x < W; x += 16) {
            for (int b = 0; b < 4; ++b) block(td[0], quant[tq[0]], &dc[0], &luma[y + (b >> 1) * 8][x + (b & 1) * 8], W);
            block(td[1], quant[tq[1]], &dc[1], &chroma[0][y / 2][x / 2], W / 2);
            block(td[2], quant[tq[2]], &dc[2], &chroma[1][y / 2][x / 2], W / 2);
        }
    }
    return 1;
}

/* RGB565, gedreht wie der Bildspeicher: Spalten von links, darin von unten nach oben */
static void to_screen(u16 *out)
{
    for (int x = 0; x < W; x += 2) {
        u16 *a = out + x * 240 + 239 - TOP, *b = a + 240;
        for (int y = 0; y < H; y += 2, a -= 2, b -= 2) {
            const int cb = chroma[0][y / 2][x / 2] - 128, cr = chroma[1][y / 2][x / 2] - 128;
            const int r = 1436 * cr >> 10, g = -(352 * cb + 731 * cr) >> 10, bl = 1815 * cb >> 10;
#define PUT(to, l) do { const int s = (l); *(to) = (u16)((clamp(s + r) >> 3) << 11 | (clamp(s + g) >> 2) << 5 | clamp(s + bl) >> 3); } while (0)
            PUT(a, luma[y][x]);
            PUT(a - 1, luma[y + 1][x]);
            PUT(b, luma[y][x + 1]);
            PUT(b - 1, luma[y + 1][x + 1]);
        }
    }
}

/* --- IMA-ADPCM ------------------------------------------------------------------------------------- */

static void adpcm(const u8 *p, s16 *out)
{
    static const s16 steps[89] = {7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66,
        73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658,
        724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428,
        4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623,
        27086, 29794, 32767};
    static const s8 moves[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
    for (int c = 0; c < 2; ++c) {
        int v = (s16)(p[4 * c] | p[4 * c + 1] << 8), index = p[4 * c + 2], at = 1;
        if (index > 88) index = 88;
        out[c] = (s16)v;
        for (const u8 *q = p + 8 + 4 * c; q + 4 <= p + BLOCK; q += 8) {
            for (int i = 0; i < 8; ++i, ++at) {
                const int n = q[i >> 1] >> (i & 1 ? 4 : 0) & 15, s = steps[index];
                int d = s >> 3;
                if (n & 1) d += s >> 2;
                if (n & 2) d += s >> 1;
                if (n & 4) d += s;
                v += n & 8 ? -d : d;
                v = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
                index += moves[n & 7];
                index = index < 0 ? 0 : index > 88 ? 88 : index;
                out[2 * at + c] = (s16)v;
            }
        }
    }
}

/* --- Abspielen ------------------------------------------------------------------------------------- */

static struct {
    FILE *f;
    u32 head[8];
    u8 *chunk;
    u16 *pictures[AHEAD];
    u32 number[AHEAD];     /* welches Filmbild im Puffer steht */
    volatile u32 made, shown; /* Puffer gefuellt, freigegeben */
    volatile int stop, ended;
    s16 *sound;
    ndspWaveBuf waves[SOUNDS];
    u32 queued;            /* Tonbloecke eingereiht */
    volatile u32 due;      /* faelliges Filmbild */
    u32 dropped, bad;
    u64 decode_ticks, start, heard, quiet; /* so weit ist der Ton, und seit wann */
} v;

static u32 due_now(void)
{
    u64 samples;
    if (v.sound != NULL && v.queued != 0) {
        u32 left = 0;
        for (int i = 0; i < SOUNDS; ++i) {
            left += v.waves[i].status == NDSP_WBUF_QUEUED || v.waves[i].status == NDSP_WBUF_PLAYING;
        }
        samples = (u64)(v.queued - left) * SAMPLES + (left != 0 ? ndspChnGetSamplePos(1) : 0);
#ifdef KH_FILM_STALL /* Test: der letzte Tonblock wird nie fertig */
        if (v.ended && samples > (u64)(v.queued - 1) * SAMPLES) samples = (u64)(v.queued - 1) * SAMPLES;
#endif
        /* Meldet der Tonprozessor den letzten Block nicht als fertig, steht diese Uhr kurz vor dem letzten Bild still und der
         * Film bliebe schwarz stehen: ist alles gelesen, laeuft sie dann ohne ihn weiter */
        if (samples != v.heard) {
            v.heard = samples;
            v.quiet = svcGetSystemTick();
        } else if (v.ended && svcGetSystemTick() - v.quiet > SYSCLOCK_ARM11 / 10) {
            samples += (svcGetSystemTick() - v.quiet) * v.head[6] / SYSCLOCK_ARM11;
        }
        return (u32)(samples * v.head[4] / ((u64)v.head[6] * v.head[5]));
    }
    return (u32)((svcGetSystemTick() - v.start) * v.head[4] / ((u64)SYSCLOCK_ARM11 * v.head[5]));
}

static void reader(void *unused)
{
    u32 frame = 0;
    (void)unused;
    while (!v.stop && frame < v.head[3]) {
        u32 size, sound;
        if (fread(&size, 4, 1, v.f) != 1) break;
        sound = size >> 31;
        size &= 0x7fffffff;
        if (size > MOST || (sound && size != BLOCK) || fread(v.chunk, 1, size, v.f) != size) break;
        if (sound) {
            ndspWaveBuf *w = &v.waves[v.queued % SOUNDS];
            if (v.sound == NULL) continue;
            while (!v.stop && (w->status == NDSP_WBUF_QUEUED || w->status == NDSP_WBUF_PLAYING)) svcSleepThread(2000000);
            if (v.stop) break;
            adpcm(v.chunk, w->data_pcm16);
            DSP_FlushDataCache(w->data_pcm16, SAMPLES * 4);
            ndspChnWaveBufAdd(1, w);
            ++v.queued;
            continue;
        }
        while (!v.stop && v.made - v.shown >= AHEAD) svcSleepThread(2000000);
        if (frame + 1 < v.due) { /* zu spaet: nicht erst dekodieren */
            ++v.dropped;
        } else {
            const u64 began = svcGetSystemTick();
            if (jpeg(v.chunk, v.chunk + size)) {
                to_screen(v.pictures[v.made % AHEAD]);
                v.number[v.made % AHEAD] = frame;
                __dmb();
                ++v.made;
            } else {
                ++v.bad;
            }
            v.decode_ticks += svcGetSystemTick() - began;
        }
        ++frame;
    }
    v.ended = 1;
}

/* --- Untertitel: <Video>.sub neben <Video>.khv (tools/subtitles.py) ----------------------------------- */

typedef struct { u32 first, end; u16 x, y, w, h; u32 at; } Subtitle; /* Bilder; Punkte spaltenweise von unten nach oben */
static struct { u8 *file; const Subtitle *lines; const u8 *pixels; u32 count, size; } subs;

static void load_subtitles(const char *video)
{
    char path[72];
    FILE *f;
    long size;
    memset(&subs, 0, sizeof(subs));
    snprintf(path, sizeof(path), "%.*s.sub", (int)strlen(video) - 4, video);
    f = kh_subtitles ? fopen(path, "rb") : NULL;
    if (f == NULL) return;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    rewind(f);
    subs.file = size >= 8 && size < 0x200000 ? malloc(size) : NULL;
    if (subs.file != NULL && fread(subs.file, 1, size, f) == (size_t)size && memcmp(subs.file, "KHU1", 4) == 0) {
        const u32 count = *(u32 *)(subs.file + 4);
        if (count <= ((u32)size - 8) / sizeof(Subtitle)) {
            subs.count = count;
            subs.lines = (const Subtitle *)(subs.file + 8);
            subs.pixels = (const u8 *)(subs.lines + count);
            subs.size = (u32)size - 8 - count * sizeof(Subtitle);
        }
    }
    fclose(f);
}

static void draw_subtitles(u16 *screen, u32 frame)
{
    for (u32 i = 0; i < subs.count; ++i) {
        const Subtitle *s = &subs.lines[i];
        const u8 *p = subs.pixels + s->at;
        if (frame < s->first || frame >= s->end || s->x + s->w > 400 || s->y + s->h > 240 || s->at > subs.size ||
            (u32)s->w * s->h > subs.size - s->at) continue;
        for (int x = s->x; x < s->x + s->w; ++x) {
            u16 *to = screen + x * 240 + 240 - s->y - s->h;
            for (int n = s->h; n > 0; --n, ++p, ++to) {
                const int a = *p & 15, l = *p >> 4;
                if (a == 0) continue;
                const int c = *to, red = c >> 11, green = c >> 5 & 63, blue = c & 31;
                *to = (u16)((red * (15 - a) + (l * 31 / 15) * a) / 15 << 11 | (green * (15 - a) + (l * 63 / 15) * a) / 15 << 5 |
                            (blue * (15 - a) + (l * 31 / 15) * a) / 15);
            }
        }
    }
}

/* --- Blenden: Film und Spiel gehen weich ineinander ueber --- */
enum { INTO = 14, FADE_IN = 9, FADE_OUT = 16 }; /* VBlanks; Bilder des Films (30 je Sekunde) */
extern const u16 *kh_gpu_read(int bottom);
extern int kh_picture_on;
extern int kh_fade_in; /* gpu.c: danach blendet das Spiel auf */

/* RGB565 auf level/32 abdunkeln, zwei Punkte zugleich */
static void dim(u16 *to, const u16 *from, int pixels, u32 level)
{
    const u32 *a = (const u32 *)from;
    u32 *b = (u32 *)to;
    for (int i = 0; i < pixels / 2; ++i) {
        const u32 p = a[i], q = p >> 16;
        const u32 low = (((p & 0xf81fu) * level >> 5) & 0xf81fu) | (((p & 0x07e0u) * level >> 5) & 0x07e0u);
        const u32 high = (((q & 0xf81fu) * level >> 5) & 0xf81fu) | (((q & 0x07e0u) * level >> 5) & 0x07e0u);
        b[i] = low | high << 16;
    }
}

/* Das letzte Bild des Spiels blendet auf beiden Schirmen ab */
extern void kh_film_dump(const u16 *picture, u32 frame);
static void game_out(void)
{
    static u16 top[240 * 400], bottom[240 * 320];
    extern int GetMasterBrightnessMain(void);
    if (!kh_picture_on || !FADES || GetMasterBrightnessMain() != 0) return; /* schon dunkel: ein altes Bild wuerde aufblitzen */
    memcpy(top, kh_gpu_read(0), sizeof(top));
    memcpy(bottom, kh_gpu_read(1), sizeof(bottom));
    for (int n = 1; n <= INTO && kh_app_running(); ++n) {
        const u32 level = 32u - 32u * (u32)n / INTO;
        gfxSetWide(false);
        dim((u16 *)gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL), top, 240 * 400, level);
        dim((u16 *)gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, NULL, NULL), bottom, 240 * 320, level);
#ifdef KH_FADE_TEST
        kh_film_dump((u16 *)gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL), 80000u + (u32)n);
#endif
        gfxFlushBuffers();
        gfxSwapBuffersGpu();
        gspWaitForVBlank();
    }
}

static void loud(float level)
{
    float mix[12] = {level, level};
    if (v.sound != NULL) ndspChnSetMix(1, mix);
}

/* Beim Ueberspringen: das letzte Filmbild und sein Ton klingen aus */
static void film_out(const u16 *picture, u32 level)
{
    static u16 keep[240 * 400];
    memcpy(keep, picture, sizeof(keep));
    if (v.sound != NULL) ndspChnSetPaused(1, false);
    for (int n = 1; n <= INTO && kh_app_running(); ++n) {
        const u32 now = level * (u32)(INTO - n) / INTO;
        dim((u16 *)gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL), keep, 240 * 400, now);
        loud((float)now / 32.0f);
        gfxFlushBuffers();
        gfxScreenSwapBuffers(GFX_TOP, false);
        gspWaitForVBlank();
    }
}

static void black(void)
{
    if (kh_picture_on) kh_gpu_read(0); /* wartet: das letzte Spielbild kaeme sonst mit falscher Breite */
    for (int n = 0; n < 2; ++n) {
        gfxSetWide(false);
        memset(gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL), 0, 240 * 400 * 2);
        memset(gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, NULL, NULL), 0, 240 * 320 * 2);
        gfxFlushBuffers();
        gfxSwapBuffersGpu();
        gspWaitForVBlank();
    }
}

void kh_film_dump(const u16 *picture, u32 frame)
{
    char name[64];
    FILE *f;
    snprintf(name, sizeof(name), "sdmc:/3ds/khdays/bilder/film%05lu.565", frame);
    f = fopen(name, "wb");
    if (f != NULL) {
        fwrite(picture, 2, 240 * 400, f);
        fclose(f);
    }
}

/* Beim Beenden mitten im Film: der Leser darf nicht weiterlaufen */
static Thread reading;
void kh_video_stop(void)
{
    v.stop = 1;
    if (reading != NULL) threadJoin(reading, 2000000000ull);
    reading = NULL;
}

int kh_video_last;

/* Bild, nach dem ein Film nur noch schwarz und stumm ist (tools/film_ends.py), sonst alle */
static u32 last_picture(const char *path, u32 pictures)
{
    static const struct { const char *name; u32 pictures, end; } ends[] = {
#if __has_include("../build/film_ends.inc") /* erst da, wenn die Videos umgewandelt sind */
#include "../build/film_ends.inc"
#endif
        {NULL, 0, 0}};
    const char *name = strrchr(path, '/');
    name = name != NULL ? name + 1 : path;
    for (int i = 0; ends[i].name != NULL; ++i) {
        const size_t n = strlen(ends[i].name);
        if (strncmp(name, ends[i].name, n) == 0 && name[n] == '.' && ends[i].pictures == pictures) return ends[i].end;
    }
    return 0xffffffffu;
}

int kh_video_play(const char *path)
{
    const u64 began = svcGetSystemTick(), away = kh_away_ticks;
    u64 away_seen = away;
    u32 shown = 0, most = kh_test_step != 0 ? 200 : 0xffffffffu, repeats = 0, last = 0;
    float mix[12] = {0.0f, 0.0f}; /* der Ton blendet mit dem Bild auf */
    u32 end, bright = 32;
    const u16 *shown_picture = NULL;
    static u16 held_picture[240 * 400];
    s32 priority = 0x30;
    Thread t = NULL;
    int ok;
    memset(&v, 0, sizeof(v));
    v.f = fopen(path, "rb");
    if (v.f == NULL) return 0;
    setvbuf(v.f, NULL, _IOFBF, 0x20000);
    ok = fread(v.head, 4, 8, v.f) == 8 && memcmp(v.head, "KHV1", 4) == 0 && v.head[1] == W && v.head[2] == H && v.head[4] != 0 &&
         v.head[5] != 0 && v.head[6] != 0 && v.head[7] == BLOCK;
    if (ok && kh_test_step == 0) most = last_picture(path, v.head[3]);
    v.chunk = malloc(MOST);
    ok = ok && v.chunk != NULL;
    for (int i = 0; i < AHEAD; ++i) {
        v.pictures[i] = calloc(240 * 400, 2);
        ok = ok && v.pictures[i] != NULL;
    }
    if (ok) {
        kh_sound_hold(1); /* die Uhr des Spiels steht, also auch sein Ton */
        load_subtitles(path);
        kh_log("Film %s: %lu Bilder, %lu Untertitel", path, v.head[3], subs.count);
        v.sound = linearAlloc(SOUNDS * (SAMPLES + 1) * 4); /* ohne ndsp kommt der Takt von der Systemuhr */
        if (v.sound != NULL && !kh_sound_output()) {
            linearFree(v.sound);
            v.sound = NULL;
        }
        if (v.sound != NULL) {
            for (int i = 0; i < SOUNDS; ++i) {
                v.waves[i].data_pcm16 = v.sound + i * (SAMPLES + 1) * 2;
                v.waves[i].nsamples = SAMPLES;
            }
            ndspChnReset(1);
            ndspChnSetInterp(1, NDSP_INTERP_POLYPHASE);
            ndspChnSetRate(1, (float)v.head[6]);
            ndspChnSetFormat(1, NDSP_FORMAT_STEREO_PCM16);
            ndspChnSetMix(1, mix);
        }
        game_out();
        black();
        v.start = svcGetSystemTick();
        svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
        t = threadCreate(reader, NULL, 0x4000, priority + 1, -2, false);
        reading = t;
        ok = t != NULL;
    }
    end = most < v.head[3] ? most : v.head[3];
    u64 moved = svcGetSystemTick(); /* seit wann dasselbe Bild steht */
    int freed = 0;
#ifdef KH_FILM_STALL
    end = most = v.head[3];
#endif
    while (ok && kh_app_running()) {
        if (kh_away_ticks != away_seen) { /* zurueck aus dem HOME-Menue: der Film geht dort weiter, wo er stand */
            v.start += kh_away_ticks - away_seen;
            if (v.quiet != 0) v.quiet += kh_away_ticks - away_seen;
            away_seen = kh_away_ticks;
            moved = svcGetSystemTick();
            gfxScreenSwapBuffers(GFX_BOTTOM, false);
        }
        const u32 due = v.due = due_now();
        kh_input_scan();
        if (kh_input_films) ++kh_input_extra;
        if ((kh_input_held() & KEY_START) != 0) {
            const u64 paused = svcGetSystemTick();
            int skip;
            if (v.sound != NULL) ndspChnSetPaused(1, true);
            skip = kh_ask_skip();
            if (skip) {
                if (shown_picture != NULL && FADES) film_out(shown_picture, bright);
                break;
            }
            if (v.sound != NULL) ndspChnSetPaused(1, false);
            v.start += svcGetSystemTick() - paused;
            if (v.quiet != 0) v.quiet += svcGetSystemTick() - paused;
            moved = svcGetSystemTick();
            away_seen = kh_away_ticks;
            continue;
        }
        if (due >= most) break;
        if (!freed && v.sound != NULL && svcGetSystemTick() - moved > SYSCLOCK_ARM11) { /* haengt der Ton mittendrin: neu ansetzen */
            freed = 1;
            ndspChnWaveBufClear(1);
            kh_log("Film: Ton haengt bei Bild %lu, neu angesetzt", last);
        }
        if (svcGetSystemTick() - moved > 4ull * SYSCLOCK_ARM11) { /* darf nicht vorkommen; nie schwarz stehen bleiben */
            kh_log("Film haengt bei Bild %lu von %lu, es geht weiter", last, v.head[3]);
            break;
        }
        while (v.made - v.shown > 1 && v.number[(v.shown + 1) % AHEAD] <= due) ++v.shown;
        if (v.made != v.shown && v.number[v.shown % AHEAD] <= due) {
            const u32 n = v.number[v.shown % AHEAD];
            const u16 *picture = v.pictures[v.shown % AHEAD];
            gfxSetWide(false); /* die Filme sind 400 Punkte breit */
            u16 *const screen = (u16 *)gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL);
            memcpy(held_picture, picture, sizeof(held_picture));
            shown_picture = held_picture;
            bright = 32;
            if (FADES) {
                if (n < FADE_IN) bright = 32u * (n + 1) / FADE_IN;
                if (n < end && end - n <= FADE_OUT) {
                    const u32 out = 32u * (end - n - 1) / FADE_OUT;
                    bright = out < bright ? out : bright;
                }
            }
            loud((float)bright / 32.0f);
            draw_subtitles(held_picture, n);
            if (bright < 32) dim(screen, held_picture, 240 * 400, bright);
            else memcpy(screen, held_picture, 240 * 400 * 2);
            gfxFlushBuffers();
            gfxScreenSwapBuffers(GFX_TOP, false);
            if (kh_test_step != 0 && (n / 60 != last / 60 || bright < 32)) kh_film_dump(screen, n);
            repeats += n > last + 1 ? n - last - 1 : 0;
            last = n;
            moved = svcGetSystemTick();
            freed = 0;
            ++shown;
            __dmb();
            ++v.shown;
        } else if (v.ended && v.made == v.shown) {
            break;
        }
        gspWaitForVBlank();
    }
    v.stop = 1;
    if (t != NULL) {
        reading = NULL;
        threadJoin(t, U64_MAX);
        threadFree(t);
        kh_log("Film zu Ende: %lu Bilder gezeigt, %lu ausgefallen, %lu unlesbar, %.1f ms je Bild, %.1f s", shown, repeats, v.bad,
               v.made != 0 ? (double)v.decode_ticks / CPU_TICKS_PER_MSEC / v.made : 0.0,
               (double)(svcGetSystemTick() - v.start) / SYSCLOCK_ARM11);
        black();
    }
    if (v.sound != NULL) {
        ndspChnWaveBufClear(1);
        ndspChnReset(1);
        svcSleepThread(20000000); /* der Tonprozessor liest den Speicher noch bis zum naechsten Takt */
        linearFree(v.sound);
    }
    for (int i = 0; i < AHEAD; ++i) free(v.pictures[i]);
    free(v.chunk);
    free(subs.file);
    memset(&subs, 0, sizeof(subs));
    fclose(v.f);
    kh_clock_skip(svcGetSystemTick() - began - (kh_away_ticks - away));
    kh_display_again = 1;
    kh_sound_hold(0);
    if (ok && FADES) kh_fade_in = 16;
    return ok;
}

int __wrap_Ov024_MobiClip_OpenStreams(MobiClipOpenRequest *r)
{
    int played = 0;
    movie_over = 0;
    for (int i = 0; i < 3 && r != NULL && kh_hd_videos && !played; ++i) {
        const char *name = r->stream[i], *slash;
        char path[64];
        int n = 0;
        if (name == NULL) continue;
        slash = strrchr(name, '/');
        name = slash != NULL ? slash + 1 : name;
        while (name[n] >= '0' && name[n] <= '9' && n < 8) ++n;
        if (n == 0) continue;
        snprintf(path, sizeof(path), "sdmc:/3ds/khdays/video/%.*s.khv", n, name);
        played = kh_video_play(path);
        kh_video_last = played ? atoi(name) : 0;
    }
    movie_over = played;
    return __real_Ov024_MobiClip_OpenStreams(r);
}

unsigned __wrap_Ov024_TickStreamSlots(void)
{
    const unsigned over = __real_Ov024_TickStreamSlots();
    if (movie_over) {
        /* wie nach START mit fertiger Abblende: das Skript der Szene springt ueber die Untertitel ans Ende */
        char *scene = NNSi_FndGetCurrentRootHeap();
        *(u16 *)(scene + 2) |= 4;
        *(int *)(scene + 0x8be8) = 0x10;
        return 1;
    }
    if (over == 0) { /* DS-Film: START hat gerade die Abblende begonnen */
        char *scene = NNSi_FndGetCurrentRootHeap();
        static int answered;
        if ((*(u16 *)(scene + 2) & 4) == 0) {
            answered = 0;
        } else if (!answered) { /* die Abblende kann schon einen Schritt weiter sein */
            const u64 paused = svcGetSystemTick(), before = kh_away_ticks;
            int skip;
            kh_sound_hold(1);
            skip = kh_ask_skip();
            if (!skip) { /* die begonnene Abblende ganz zuruecknehmen */
                *(u16 *)(scene + 2) &= (u16)~4;
                *(int *)(scene + 0x8be8) = -1;
                if (data_ov024_02093a20[1] == scene) data_ov024_02093a20[0] = NULL;
            }
            answered = skip;
            kh_clock_skip(svcGetSystemTick() - paused - (kh_away_ticks - before));
            kh_sound_hold(0);
        }
    }
    return over;
}
