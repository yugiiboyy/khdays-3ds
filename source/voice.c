/* Roxas' Stimme zu den Tagebuch-Seiten der ersten Tage (HD-Paket: hd000, hd003, hd007a bis e; schwarzes Bild, nur Ton).
 * Seite und Text bleiben die des Spiels. Zuordnung nach port/movies/hd_scenes.txt aus khdays-port (MIT).
 * video/mnl_<n>.pcm: 32000 Hz, mono, s16 (tools/voices.py). */
#include <3ds.h>
#include <stdio.h>
#include <string.h>
#include "kh3ds.h"

extern int kh_hd_scenes, kh_sound_output(void), GameState_GetField(int field, int bits);
extern void *__real_Ov007_SceneInit(int a, int b, int c, int d);
extern int __real_Ov007_RequestSceneChange(void);

enum { PARTS = 6, PART = 4096, CHANNEL = 2 }; /* 6 x 128 ms Vorrat */
static struct { FILE *f; s16 *sound; ndspWaveBuf waves[PARTS]; Thread thread; volatile int stop; } v;

static void reader(void *unused)
{
    (void)unused;
    for (int i = 0; !v.stop; i = (i + 1) % PARTS) {
        ndspWaveBuf *w = &v.waves[i];
        while (!v.stop && (w->status == NDSP_WBUF_QUEUED || w->status == NDSP_WBUF_PLAYING)) svcSleepThread(10000000);
        if (v.stop) break;
        w->nsamples = fread(w->data_pcm16, 2, PART, v.f);
        if (w->nsamples == 0) break;
        DSP_FlushDataCache(w->data_pcm16, PART * 2);
        ndspChnWaveBufAdd(CHANNEL, w);
    }
}

static void stop(void)
{
    if (v.f == NULL) return;
    v.stop = 1;
    if (v.thread != NULL) {
        threadJoin(v.thread, U64_MAX);
        threadFree(v.thread);
    }
    ndspChnWaveBufClear(CHANNEL);
    ndspChnReset(CHANNEL);
    svcSleepThread(10000000); /* der Tonprozessor liest den Speicher noch bis zum naechsten Takt */
    linearFree(v.sound);
    fclose(v.f);
    memset(&v, 0, sizeof(v));
}

void kh_voice_stop(void) { stop(); }

void *__wrap_Ov007_SceneInit(int a, int b, int c, int d)
{
    const int day = GameState_GetField(0, 9), record = day >= 7 && day <= 13 ? day - 6 : 0;
    void *const next = __real_Ov007_SceneInit(a, b, c, d);
    char path[64];
    float mix[12] = {0.9f, 0.9f};
    s32 priority = 0x30;
    stop();
    snprintf(path, sizeof(path), "sdmc:/3ds/khdays/video/mnl_%d.pcm", record);
    if (!kh_hd_scenes || !kh_sound_output() || (v.f = fopen(path, "rb")) == NULL) {
        kh_log("Tagebuch %d: ohne Stimme", record);
        return next;
    }
    v.sound = linearAlloc(PARTS * PART * 2);
    if (v.sound == NULL) {
        fclose(v.f);
        v.f = NULL;
        return next;
    }
    for (int i = 0; i < PARTS; ++i) v.waves[i].data_pcm16 = v.sound + i * PART;
    ndspChnReset(CHANNEL);
    ndspChnSetInterp(CHANNEL, NDSP_INTERP_POLYPHASE);
    ndspChnSetRate(CHANNEL, 32000.0f);
    ndspChnSetFormat(CHANNEL, NDSP_FORMAT_MONO_PCM16);
    ndspChnSetMix(CHANNEL, mix);
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    v.thread = threadCreate(reader, NULL, 0x2000, priority - 1, -2, false);
    kh_log("Tagebuch %d: mit Stimme", record);
    return next;
}

int __wrap_Ov007_RequestSceneChange(void)
{
    stop();
    return __real_Ov007_RequestSceneChange();
}
