/* Musik von der Karte, unabhaengig vom Spiel: Das Spiel fuellt den Ring seiner Musik nur, wenn sein Faden drankommt. Beim Laden
 * geschieht das nicht, und der Ton wiederholt das alte Stueck. sound/stream_reader.c (khdays-port, MIT) macht dieselben Werte aus
 * der Datei; hier bekommt es seinen Vorrat: vier Bloecke voraus, von einem eigenen Faden gelesen. */
#include <3ds.h>
#include <fcntl.h>
#include <malloc.h>
#include <string.h>
#include <unistd.h>
#include "../build/port/runtime/core/rom.h"
#include "../build/port/runtime/core/window.h"
#include "../build/port/runtime/sound/sound_bridge.h"
#include "../build/port/sound/stream_reader.h"
#include "kh3ds.h"
#include "streams.h"

#define PIECE 0x4000u
enum { PIECES = 6, AHEAD = 4 };

typedef struct Store {
    u32 top, bottom, at;
    int in_memory;
    volatile u32 want; /* Stueck, das gerade gebraucht wird, + 1 */
    volatile u32 piece[PIECES]; /* + 1; 0: leer */
    u32 used[PIECES], clock;
    u8 *data;
} Store;

static Store store[KHDAYS_STREAM_PLAYERS];
static KhdaysStreams *streams;
static KhdaysSoundSource source;
static LightLock keep; /* die Stuecke */
static LightEvent more;
static int file = -1;
static volatile u32 late;

u32 kh_streams_late(void)
{
    const u32 n = late;
    late = 0;
    return n;
}

/* Den Platz fuer Stueck `n`; -1: es liegt schon da. Mit gehaltenem Schloss. */
static int place(Store *s, u32 n)
{
    int oldest = 0;
    for (int i = 0; i < PIECES; ++i) {
        if (s->piece[i] == n + 1) return -1;
        if (s->used[i] < s->used[oldest]) oldest = i;
    }
    return oldest;
}

static LightLock reading; /* Dateistelle und Lesen gehoeren zusammen */
static void from_card(u32 n, u8 *to)
{
    long got;
    LightLock_Lock(&reading);
    got = lseek(file, (off_t)(n * PIECE), SEEK_SET) < 0 ? 0 : (long)read(file, to, PIECE);
    LightLock_Unlock(&reading);
    if (got < 0) got = 0;
    if ((u32)got < PIECE) memset(to + got, 0, PIECE - (u32)got);
}

/* Holt Stueck `n`, falls es fehlt. Gelesen wird in `buffer`, damit das Schloss nur fuers Umkopieren gehalten ist. */
static int fetch(Store *s, u32 n, u8 *buffer)
{
    int i;
    LightLock_Lock(&keep);
    i = place(s, n);
    LightLock_Unlock(&keep);
    if (i < 0) return 0;
    from_card(n, buffer);
    LightLock_Lock(&keep);
    i = place(s, n);
    if (i >= 0) {
        memcpy(s->data + (u32)i * PIECE, buffer, PIECE);
        s->used[i] = ++s->clock;
        s->piece[i] = n + 1;
    }
    LightLock_Unlock(&keep);
    return 1;
}

static void loader(void *unused)
{
    static u8 buffer[PIECE] __attribute__((aligned(0x1000)));
    (void)unused;
    for (;;) {
        LightEvent_Wait(&more);
        if (kh_leaving) return;
        for (int p = 0; p < KHDAYS_STREAM_PLAYERS; ++p) {
            Store *s = &store[p];
            for (u32 k = 0; k < AHEAD; ++k) {
                const u32 now = s->want;
                if (now == 0 || s->data == NULL || (now - 1 + k) * PIECE >= s->bottom) break;
                fetch(s, now - 1 + k, buffer);
            }
        }
    }
}

/* Der Tonthread, mit gehaltenem Tonschloss */
static u32 read_stream(void *context, u32 offset, void *destination, u32 size)
{
    static u8 buffer[PIECE] __attribute__((aligned(0x1000)));
    Store *s = &store[(size_t)context];
    u8 *to = destination;
    u32 from = s->top + s->at + offset, left, done;
    if (s->in_memory) {
        memcpy(to, KHDAYS_W(s->at + offset), size);
        return size;
    }
    left = from < s->bottom ? s->bottom - from : 0;
    if (size > left) size = left;
    done = size;
    while (size != 0) {
        const u32 n = from / PIECE, at = from % PIECE, part = size < PIECE - at ? size : PIECE - at;
        int found = 0;
        if (s->want != n + 1) {
            s->want = n + 1;
            LightEvent_Signal(&more);
        }
        while (!found) {
            LightLock_Lock(&keep);
            for (int i = 0; i < PIECES && !found; ++i) {
                if (s->piece[i] == n + 1) {
                    memcpy(to, s->data + (u32)i * PIECE + at, part);
                    s->used[i] = ++s->clock;
                    found = 1;
                }
            }
            LightLock_Unlock(&keep);
            if (!found) {
                ++late;
                fetch(s, n, buffer);
            }
        }
        to += part;
        from += part;
        size -= part;
    }
    return done;
}

static int bind_ring(void *context, int channel, uint32_t sad, uint32_t len, int format)
{
    return khdays_streams_bind(context, channel, (u32)KHDAYS_W(sad), len, format);
}

const KhdaysSoundSource *kh_streams_source(void) { return streams != NULL ? &source : NULL; }

/* Nur mit gehaltenem Tonschloss (sound.c) */
int kh_streams_prepared(int player, int channels, const u8 *channel, u32 ring, u32 ring_bytes, const void *header, u32 file_at,
                        int in_memory, u32 top, u32 bottom, u32 start_sample, int mono)
{
    KhdaysStreamPrepared p;
    Store *s;
    if (player < 0 || player >= KHDAYS_STREAM_PLAYERS || channels < 1 || channels > KHDAYS_STREAM_CHANNELS) return 0;
    if (streams == NULL) {
        Thread t;
        file = open("sdmc:/3ds/khdays/days.nds", O_RDONLY);
        if (file < 0) return 0;
        streams = khdays_streams_new((const int8_t *)KHDAYS_W(KHDAYS_NNS_ADPCM_INDEX_TABLE),
                                     (const int16_t *)KHDAYS_W(KHDAYS_NNS_ADPCM_STEP_TABLE));
        if (streams == NULL) return 0;
        LightLock_Init(&keep);
        LightLock_Init(&reading);
        LightEvent_Init(&more, RESET_ONESHOT);
        source.context = streams;
        source.bind = bind_ring;
        source.sample = khdays_streams_sample;
        t = kh_thread("Musik", loader, &more, 0x2000, 0x2c, 2);
        if (t == NULL) t = kh_thread("Musik", loader, &more, 0x2000, 0x2c, -2);
        kh_log("Musik: eigener Leser%s", t == NULL ? " ohne Faden" : "");
    }
    s = &store[player];
    LightLock_Lock(&keep);
    s->want = 0;
    memset((void *)s->piece, 0, sizeof(s->piece));
    memset(s->used, 0, sizeof(s->used));
    if (s->data == NULL && !in_memory) s->data = malloc(PIECES * PIECE);
    s->top = top;
    s->bottom = bottom;
    s->at = file_at;
    s->in_memory = in_memory;
    if (!in_memory && s->data != NULL) { /* der Anfang kommt aus dem Vorrat des Spiels: es hat ihn eben gelesen */
        const u32 n = (top + file_at) / PIECE;
        for (u32 i = 0; i < 2; ++i) {
            khdays_rom_read((n + i) * PIECE, s->data + i * PIECE, PIECE);
            s->used[i] = ++s->clock;
            s->piece[i] = n + i + 1;
        }
        s->want = n + 1;
    }
    LightLock_Unlock(&keep);
    if (!in_memory && s->data == NULL) return 0;
    if (!in_memory) LightEvent_Signal(&more);
    memset(&p, 0, sizeof(p));
    p.player = player;
    p.channels = channels;
    memcpy(p.channel, channel, (size_t)channels);
    p.ring = (u32)KHDAYS_W(ring);
    p.ring_bytes = ring_bytes;
    memcpy(p.header, header, sizeof(p.header));
    p.start_sample = start_sample;
    p.mono = mono;
    khdays_streams_prepared(streams, &p, (KhdaysStreamFile){(void *)(size_t)player, read_stream});
    return 1;
}
