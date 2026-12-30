/* Menueklaenge aus Kingdom Hearts II: kh2/klang/menu<n>.pcm, 32000 Hz, mono, s16 (tools/kh2_tones.py liest sie aus der ISO).
 * Fehlt einer, klingt wie bisher der des Spiels. */
#include <3ds.h>
#include <stdio.h>
#include <string.h>
#include "kh3ds.h"
#include "slots.h"

extern int kh_sound_output(void);
extern void PlaySound(int bank, int id);
enum { FIRST = 3, CHANNELS = 2, MOST = 32000 * 3 };
static struct { s16 *pcm; u32 n; } tone[KH_TONES];
static ndspWaveBuf wave[CHANNELS];

void kh_tones_load(void)
{
    static int done;
    if (done) return;
    done = 1;
    for (int i = 0; i < KH_TONES; ++i) {
        char path[64];
        FILE *f;
        long bytes;
        snprintf(path, sizeof(path), "sdmc:/3ds/khdays/kh2/klang/menu%d.pcm", i);
        if ((f = fopen(path, "rb")) == NULL) continue;
        fseek(f, 0, SEEK_END);
        bytes = ftell(f);
        rewind(f);
        if (bytes > 2 && bytes <= MOST * 2 && (tone[i].pcm = linearAlloc((size_t)bytes)) != NULL) {
            tone[i].n = fread(tone[i].pcm, 2, (size_t)bytes / 2, f);
            DSP_FlushDataCache(tone[i].pcm, (u32)bytes);
        }
        fclose(f);
        kh_log("Menueklang %d: %lu Werte", i, tone[i].n);
    }
}

void kh_menu_sound(int which)
{
    static const int days[KH_TONES] = {0, 1, 3, 4, 1, 0x39};
    static int next;
    float mix[12] = {0.8f, 0.8f};
    const int c = FIRST + next;
    ndspWaveBuf *const w = &wave[next];
    if (!kh_sound_output()) return;
    kh_tones_load();
    if (tone[which].n == 0) {
        PlaySound(0, days[which]);
        return;
    }
    next = (next + 1) % CHANNELS;
    ndspChnWaveBufClear(c);
    ndspChnReset(c);
    ndspChnSetInterp(c, NDSP_INTERP_POLYPHASE);
    ndspChnSetRate(c, 32000.0f);
    ndspChnSetFormat(c, NDSP_FORMAT_MONO_PCM16);
    ndspChnSetMix(c, mix);
    memset(w, 0, sizeof(*w));
    w->data_pcm16 = tone[which].pcm;
    w->nsamples = tone[which].n;
    ndspChnWaveBufAdd(c, w);
}
