/* Ton: der in C nachgebaute ARM7-Tontreiber (port/sound/snd7_*.c aus khdays-port, MIT) ueber sechzehn Kanaelen,
 * vorangetrieben von einem eigenen Thread, ausgegeben ueber ndsp. Aufbau nach runtime/sound/sound_bridge.c. */
#include <3ds.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "../build/port/runtime/core/arm7.h"
#include "../build/port/runtime/core/clock.h"
#include "../build/port/runtime/core/rom.h"
#include "../build/port/runtime/core/window.h"
#include "../build/port/sound/snd7_native.h"
#include "kh3ds.h"
#include "streams.h"

#define CYCLES 1024u /* je Ausgabewert, wie auf dem DS: 32728 Hz */
#define RATE 32728.498f
#define FRAMES 512
#define BLOCKS 8
#define BEHIND (KHDAYS_CLOCK_HZ / 125)

extern u32 kh_test_step;
extern int kh_fast;

static const KhdaysSnd7Driver *driver;
static KhdaysSoundHw hw;
static u64 driver_time, next_sample;
static LightLock lock;
static int output; /* ndsp laeuft */
static ndspWaveBuf waves[BLOCKS];
static s16 *samples, filling[FRAMES * 2];
static int filled, next_wave;
static u32 lost, peak, gaps;
static u64 busy_ticks;
static FILE *recording; /* Testbetrieb: bilder/ton.raw, s16 stereo */
static u8 segment[KHDAYS_SND7_SEGMENT_SIZE];
static struct { u32 reload, scale; int psg; } weight[16];

/* --- Antworten an das Spiel ------------------------------------------------------------ */

static struct { u32 tag, data, err; } replies[256];
static volatile u32 reply_in, reply_out;

static void reply(void *context, uint32_t tag, uint32_t data, uint32_t err)
{
    (void)context;
    if (reply_in - reply_out < 256) {
        replies[reply_in % 256].tag = tag;
        replies[reply_in % 256].data = data;
        replies[reply_in % 256].err = err;
        __dmb();
        ++reply_in;
    }
    khdays_clock_wake();
}

static void take_replies(void)
{
    while (reply_out != reply_in) {
        const u32 n = reply_out % 256;
        __dmb();
        khdays_arm7_reply(replies[n].tag, replies[n].data, replies[n].err);
        ++reply_out;
    }
}

/* --- Kanaele und Ausgabe ------------------------------------------------------------------ */

static const uint8_t *sample_memory(uint32_t address, int channel)
{
    const u32 a = (u32)KHDAYS_W(address);
    (void)channel;
    return (a >= 0x0a000000u && a < 0x0a400000u) || (a >= 0x0b7f8000u && a < 0x0b810000u) ||
                   (a >= 0x08000000u && a < 0x09000000u)
               ? (const uint8_t *)a : NULL;
}

static void block_full(void)
{
    ndspWaveBuf *w = &waves[next_wave];
    filled = 0;
    if (recording != NULL) {
        fwrite(filling, 1, sizeof(filling), recording);
    }
    if (!output || kh_fast || kh_test_step != 0) {
        return;
    }
    if (w->status == NDSP_WBUF_QUEUED || w->status == NDSP_WBUF_PLAYING) {
        ++lost; /* das Spiel ist der Ausgabe voraus */
        return;
    }
    if (waves[(next_wave + BLOCKS - 1) % BLOCKS].status != NDSP_WBUF_QUEUED &&
        waves[(next_wave + BLOCKS - 1) % BLOCKS].status != NDSP_WBUF_PLAYING) {
        /* der Vorrat ist leer: drei stille Bloecke (47 ms) voraus, damit der naechste Stau nicht zu hoeren ist */
        ++gaps;
        for (int i = 0; i < 3; ++i) {
            w = &waves[next_wave];
            memset(w->data_pcm16, 0, sizeof(filling));
            DSP_FlushDataCache(w->data_pcm16, sizeof(filling));
            ndspChnWaveBufAdd(0, w);
            next_wave = (next_wave + 1) % BLOCKS;
        }
        w = &waves[next_wave];
    }
    memcpy(w->data_pcm16, filling, sizeof(filling));
    DSP_FlushDataCache(w->data_pcm16, sizeof(filling));
    ndspChnWaveBufAdd(0, w);
    next_wave = (next_wave + 1) % BLOCKS;
}

/* Wert des Kanals zwischen seinen letzten Abtastwerten (kubisch, 15 Bit Nachkomma): das DS haelt den letzten Wert, das rauscht
 * und klirrt bei tiefen Raten. Rechteck und Rauschen (PSG) bleiben kantig. */
static inline s32 smooth(int n)
{
    const KhdaysSoundChannel *c = &hw.channels[n];
    const u32 reload = weight[n].reload;
    const s32 p0 = c->history[2], p1 = c->history[1], p2 = c->history[0], p3 = c->sample;
    s32 t, a, b, d;
    if (!c->playing || weight[n].psg) return c->sample;
    if ((p0 | p1 | p2 | p3) == 0) return 0;
    t = c->counter > reload ? (s32)((c->counter - reload) * weight[n].scale >> 16) : 0;
    if (t > 32767) t = 32767;
    a = 3 * (p1 - p2) + p3 - p0;
    b = 2 * p0 - 5 * p1 + 4 * p2 - p3;
    d = p2 - p0;
    a = (s32)((s64)a * t >> 15) + b;
    a = (s32)((s64)a * t >> 15) + d;
    a = p1 + (s32)((s64)a * t >> 16);
    return a > 32767 ? 32767 : a < -32768 ? -32768 : a;
}

/* Begrenzer: laute Stellen werden fuer kurze Zeit leiser, statt oben abgeschnitten zu werden. Er sieht LOOK Werte voraus. */
#define LOOK 64
#define CEILING 31000
static s32 ahead[LOOK][2], gain = 1 << 16, hold_gain = 1 << 16;
static u32 ahead_at, hold_left, limited;

static void limit(s32 *l, s32 *r)
{
    const s32 al = *l < 0 ? -*l : *l, ar = *r < 0 ? -*r : *r, top = al > ar ? al : ar;
    s32 *const slot = ahead[ahead_at], out_l = slot[0], out_r = slot[1];
    if (top > CEILING) {
        const s32 need = (s32)(((s64)CEILING << 16) / top);
        if (need <= hold_gain) hold_gain = need, hold_left = LOOK * 24;
        ++limited;
    }
    if (hold_left != 0) --hold_left;
    else if (hold_gain < 1 << 16) hold_gain += ((1 << 16) - hold_gain >> 13) + 1; /* etwa eine Viertelsekunde zurueck */
    if (gain > hold_gain) gain -= (gain - hold_gain >> 4) + 1; /* in LOOK Werten unten */
    else gain = hold_gain;
    slot[0] = *l;
    slot[1] = *r;
    ahead_at = (ahead_at + 1) % LOOK;
    *l = (s32)((s64)out_l * gain >> 16);
    *r = (s32)((s64)out_r * gain >> 16);
}

/* Die Kanaele bis `cycle`; zwischen zwei Aufrufen aendert der Treiber keine Lautstaerke. */
static void run(void *context, uint64_t cycle)
{
    static const u8 shift[4] = {0, 1, 2, 4};
    s32 left[16], right[16];
    const u32 soundcnt = khdays_sound_hw_read(&hw, 0x100, 2);
    const s32 master = (soundcnt & 0x8000) ? (s32)(soundcnt & 0x7f) + ((soundcnt & 0x7f) == 127) : 0;
    (void)context;
    if (next_sample > cycle) {
        return;
    }
    for (int n = 0; n < 16; ++n) {
        const u32 cnt = khdays_sound_hw_control(&hw, n);
        const s32 volume = (s32)(cnt & 0x7f) + ((cnt & 0x7f) == 127), pan = (s32)(cnt >> 16 & 0x7f) + ((cnt >> 16 & 0x7f) == 127);
        const int muted = (n == 1 && (soundcnt & 0x1000)) || (n == 3 && (soundcnt & 0x2000));
        left[n] = muted ? 0 : volume * (128 - pan) >> shift[cnt >> 8 & 3];
        right[n] = muted ? 0 : volume * pan >> shift[cnt >> 8 & 3];
        weight[n].reload = khdays_sound_hw_read(&hw, n * 16 + 8, 2);
        weight[n].scale = 0x80000000u / (0x10000u - weight[n].reload); /* 15 Bit, 16 Nachkommastellen */
        weight[n].psg = (cnt >> 29 & 3) == 3;
    }
    while (next_sample <= cycle) {
        s32 l = 0, r = 0;
        khdays_sound_hw_step(&hw, CYCLES);
        for (int n = 0; n < 16; ++n) {
            const s32 s = (left[n] | right[n]) != 0 ? smooth(n) : 0;
            if (s != 0) {
                l += s * left[n] >> 10; /* 16 Bit mal 14 Bit; bis hier vier Nachkommastellen */
                r += s * right[n] >> 10;
            }
        }
        /* wie das DS: 1/64 Gesamtskala, dann 10 Bit mal 64, hier ohne das Runden auf 10 Bit */
        l = (s32)((s64)l * master >> 11);
        r = (s32)((s64)r * master >> 11);
        limit(&l, &r);
        l = l > 32767 ? 32767 : l < -32768 ? -32768 : l;
        r = r > 32767 ? 32767 : r < -32768 ? -32768 : r;
        peak = (u32)(l < 0 ? -l : l) > peak ? (u32)(l < 0 ? -l : l) : peak;
        filling[filled * 2] = (s16)l;
        filling[filled * 2 + 1] = (s16)r;
        next_sample += CYCLES;
        if (++filled == FRAMES) {
            block_full();
        }
    }
    hw.clock = next_sample;
}

static const KhdaysSnd7Host host = {NULL, run, reply};

/* --- Zeit ------------------------------------------------------------------------------------ */

static void advance_locked(u64 cycle)
{
    if (cycle > driver_time) {
        if (cycle - driver_time > KHDAYS_CLOCK_HZ) { /* nach einer langen Pause nicht nachholen */
            const u64 skipped = cycle - driver_time - KHDAYS_CLOCK_HZ / 60;
            next_sample += skipped - skipped % CYCLES;
        }
        driver->advance(cycle);
        driver_time = cycle;
    }
}

static int on_hold;
static volatile int away; /* das HOME-Menue liegt davor */

/* Rechnet der Tonthread gerade, legt das Spiel seine Befehle hier ab, statt auf ihn zu warten (bis zu 1 ms je Befehl).
 * Nur das Spiel schreibt; gelesen wird mit gehaltenem Schloss, die Reihenfolge bleibt. */
static struct { u32 data, err; } words[256];
static volatile u32 word_in, word_out;
static u32 put_off;

static void words_locked(void)
{
    while (word_out != word_in) {
        const u32 n = word_out % 256;
        __dmb();
        driver->word(words[n].data, words[n].err);
        __dmb();
        ++word_out;
    }
}

/* Die Uhr des Tons: die wirkliche Zeit. Die Uhr des Spiels haelt an, wenn ein Bild zu lange dauert; die Musik soll das nicht.
 * Im Testbetrieb laeuft er mit dem Spiel. Nur mit gehaltenem Schloss. */
static u64 sound_now(void)
{
    static u64 last_real, last_game, sum;
    const u64 real = svcGetSystemTick() / 8, game = khdays_clock_cycles();
    if (last_real == 0) {
        sum = game;
    } else if (kh_fast || kh_test_step != 0) {
        sum += game > last_game ? game - last_game : 0;
    } else if (!on_hold && !away) {
        sum += real - last_real;
    }
    last_real = real;
    last_game = game;
    return sum;
}

void kh_sound_hold(int on)
{
    LightLock_Lock(&lock);
    sound_now();
    on_hold = on;
    LightLock_Unlock(&lock);
}

void kh_sound_away(int on)
{
    LightLock_Lock(&lock);
    sound_now();
    away = on;
    LightLock_Unlock(&lock);
}

static void sound_thread(void *unused)
{
    u32 rounds = 0;
    u64 since = svcGetSystemTick();
    (void)unused;
    while (!kh_leaving) {
        u64 began;
        svcSleepThread(4000000);
        began = svcGetSystemTick();
        LightLock_Lock(&lock);
        if (driver != NULL && !on_hold && !away) {
            advance_locked(sound_now());
        }
        if (driver != NULL) words_locked();
        LightLock_Unlock(&lock);
        busy_ticks += svcGetSystemTick() - began;
        if (++rounds == 5000) {
            const u64 now = svcGetSystemTick();
            kh_log("Ton: %.1f %% eines Kerns, %lu Bloecke verworfen, %lu Luecken, Spitze %lu, %lu Werte begrenzt, %lu Befehle ohne Warten, %lu mal Musik zu spaet", 100.0 * (double)busy_ticks / (double)(now - since),
                   lost, gaps, peak, limited, put_off, kh_streams_late());
            rounds = lost = peak = gaps = limited = put_off = 0;
            busy_ticks = 0;
            since = now;
        }
    }
}

int khdays_sound_bridge_word(u32 data, u32 err)
{
    u64 now;
    if (driver == NULL) {
        return 0;
    }
    if (kh_fast || kh_test_step != 0 || word_in - word_out >= 256) {
        LightLock_Lock(&lock);
    } else if (LightLock_TryLock(&lock) != 0) {
        const u32 n = word_in % 256;
        words[n].data = data;
        words[n].err = err;
        __dmb();
        ++word_in;
        ++put_off;
        take_replies();
        return 1;
    }
    words_locked();
    now = sound_now();
    if (now > driver_time + BEHIND) { /* sonst gilt der Befehl hoechstens 8 ms frueher */
        advance_locked(now);
    }
    driver->word(data, err);
    LightLock_Unlock(&lock);
    take_replies();
    return 1;
}

/* An den Ereignispunkten des Spiels: faellige Wecker des Treibers nachholen, Antworten uebernehmen. */
void khdays_sound_bridge_event(u64 cycle)
{
    if (driver == NULL) {
        return;
    }
    (void)cycle;
    if (kh_fast || kh_test_step != 0) { /* Vorspulen: der Tonthread kommt nicht nach */
        LightLock_Lock(&lock);
        cycle = sound_now();
        if (cycle > driver_time + BEHIND && driver->next_event() <= cycle) {
            advance_locked(cycle);
        }
        LightLock_Unlock(&lock);
    } else if (word_in != word_out && LightLock_TryLock(&lock) == 0) {
        words_locked();
        LightLock_Unlock(&lock);
    }
    take_replies();
}

/* --- Start ------------------------------------------------------------------------------------- */

static int load_segment(void)
{
    const u8 *header = khdays_rom_header();
    const u32 rom = *(const u32 *)(header + 0x30), ram = *(const u32 *)(header + 0x38), size = *(const u32 *)(header + 0x3c);
    u32 hash = 0x811c9dc5u;
    if (ram != KHDAYS_SND7_ARM7_RAM || size < KHDAYS_SND7_SEGMENT_OFFSET + KHDAYS_SND7_SEGMENT_SIZE) {
        return 0;
    }
    khdays_rom_read(rom + KHDAYS_SND7_SEGMENT_OFFSET, segment, KHDAYS_SND7_SEGMENT_SIZE);
    for (u32 i = 0; i < KHDAYS_SND7_SEGMENT_SIZE; ++i) {
        hash = (hash ^ segment[i]) * 0x01000193u;
    }
    if (hash != KHDAYS_SND7_SEGMENT_FNV1A) {
        return 0;
    }
    khdays_snd7_native_set_segment(segment);
    return 1;
}

static int start_driver(void)
{
    const u64 now = sound_now();
    khdays_sound_hw_reset(&hw, sample_memory);
    khdays_sound_hw_write(&hw, 0x104, 2, 0x200);
    hw.source = kh_streams_source();
    next_sample = driver_time = hw.clock = now;
    reply_out = reply_in;
    driver = &khdays_snd7_native;
    if (!driver->start(&hw, &host, now)) {
        driver = NULL;
    }
    return driver != NULL;
}

void kh_sound_reset(void)
{
    if (driver != NULL) {
        LightLock_Lock(&lock);
        word_out = word_in;
        start_driver();
        LightLock_Unlock(&lock);
    }
}

int kh_sound_output(void) { return output; }

/* Das Spiel hat eine Musik bereitgelegt: ihre Kanaele spielen ab jetzt aus der Datei, nicht aus dem Ring des Spiels */
void khdays_sound_stream_prepared(int player, int number, int channels, const u8 *channel, u32 ring, u32 ring_bytes,
                                  const void *head, u32 file_at, int in_memory, u32 top, u32 bottom, u32 start_sample, int mono)
{
    int ok;
    if (driver == NULL) return;
    LightLock_Lock(&lock);
    ok = kh_streams_prepared(player, channels, channel, ring, ring_bytes, head, file_at, in_memory, top, bottom, start_sample, mono);
    hw.source = kh_streams_source();
    LightLock_Unlock(&lock);
    kh_log("Musik: Stueck %d auf Spieler %d, %d Kanaele%s", number, player, channels, ok ? "" : ", aus dem Ring des Spiels");
}

void kh_sound_init(void)
{
    static const int cores[] = {2, 1, -2};
    Result r;
    s32 priority = 0x30;
    Thread t = NULL;
    LightLock_Init(&lock);
    if (!load_segment() || !start_driver()) {
        kh_log("Ton: aus, der Tontreiber im ROM ist nicht der erwartete");
        return;
    }
    r = ndspInit();
    if (R_FAILED(r)) {
        kh_log("Ton: keine Ausgabe (%08lx). Fehlt sdmc:/3ds/dspfirm.cdc? Rosalina-Menue: Miscellaneous, Dump DSP firmware",
               (u32)r);
    } else if ((samples = linearAlloc(BLOCKS * FRAMES * 4)) != NULL) {
        float mix[12] = {1.0f, 1.0f};
        ndspSetOutputMode(NDSP_OUTPUT_STEREO);
        ndspChnReset(0);
        ndspChnSetInterp(0, NDSP_INTERP_POLYPHASE);
        ndspChnSetRate(0, RATE);
        ndspChnSetFormat(0, NDSP_FORMAT_STEREO_PCM16);
        ndspChnSetMix(0, mix);
        for (int i = 0; i < BLOCKS; ++i) {
            waves[i].data_pcm16 = samples + i * FRAMES * 2;
            waves[i].nsamples = FRAMES;
        }
        output = 1;
    }
    if (access("sdmc:/3ds/khdays/bilder/an.txt", 0) == 0) {
        recording = fopen("sdmc:/3ds/khdays/bilder/ton.raw", "wb");
        if (recording != NULL) {
            setvbuf(recording, NULL, _IOFBF, 0x40000); /* selten schreiben: jeder Zugriff haelt den Tonthread auf */
        }
    }
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    for (int i = 0; i < 3 && t == NULL; ++i) {
        t = kh_thread("Ton", sound_thread, NULL, 0x8000, priority - 3, cores[i]);
    }
    kh_log("Ton: Treiber laeuft%s%s", output ? ", Ausgabe ueber ndsp" : "", t == NULL ? ", aber kein Thread" : "");
}
