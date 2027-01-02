#ifndef KH_GPU_H
#define KH_GPU_H
#include <3ds.h>
#include <citro3d.h>
#include "fast2d.h"
#include "hud.h"
#include "../build/port/gfx/g3d.h"

#define KH_BUFFERS 2
typedef struct KhVtx {
    float x, y, z, w;
    u8 rgba[4];
    float u, v;
} KhVtx;
/* Die Ebenen eines Werks im linearen Speicher; der 2D-Kern fuellt sie, der Grafikchip liest sie. */
typedef struct KhLayers {
    uint16_t *back;
    uint32_t *front;
    uint16_t *label; /* Schrift des Kommandomenues (hud.h), nur Werk A */
    Kh2dResult result;
    int fresh; /* seit dem letzten gezeigten Bild neu gezeichnet */
} KhLayers;

/* Bildoptionen, aus sdmc:/3ds/khdays/optionen.txt (main.c) */
typedef struct KhVideo {
    int wide;   /* 3D auf den ganzen oberen Bildschirm (400 statt 320 Punkte) */
    int smooth; /* Texturen weichzeichnen */
    int figures; /* Helligkeit der KH2-Figuren in Prozent: ihre Texturen rechnen mit Licht ueber Weiss hinaus */
    int aa;     /* 0: 240x400, 1: 480x400, 2: 480x800 Punkte, beim Kopieren gemittelt */
} KhVideo;
extern KhVideo kh_video;

/* Ueberblendungen des Spiels (Bildaufnahme des DS, DISPCAPCNT): das zuletzt gezeigte obere Bild liegt mit kh_mix_keep
 * (0 bis 1) ueber dem neuen. display.c liest die Register, gpu.c haelt das Bild fest. */
extern int kh_mix, kh_mix_grab;
extern float kh_mix_keep;

int kh_gpu_init(void);
/* Ein Bild: Werk A und B, die 3D-Liste (oder NULL) mit den Registern, die dazu galten. 0: Grafikchip noch beschaeftigt. */
/* Dreiecke fuer hud.c, in DS-Bildpunkten; Farbe 128 = unveraendert. blend: 0 darueber, 1 dazu, 2 abziehen */
void kh_gpu_triangles(C3D_Tex *tex, int blend, const KhVtx *v, int first, int count);
int kh_gpu_present(const KhLayers *a, const KhLayers *b, const KhHud *hud, int a_upper, const KhdaysG3dList *list, const uint8_t *io,
                   const KhdaysVramPages *vram, uint32_t vram_generation, int draw_a, int draw_b);
/* Ein stehendes Bild abgedunkelt, davor die Menueteile aus h (ask.c) */
int kh_gpu_ask_begin(const uint16_t *picture);
void kh_gpu_ask(const KhHud *h);
void kh_gpu_ask_end(void);
/* Beide Bildschirme als RGB565, gedreht: oben 240x400, unten 240x320 (nur Testbetrieb). */
const uint16_t *kh_gpu_read(int bottom);
float kh_gpu_time(void);
#endif
