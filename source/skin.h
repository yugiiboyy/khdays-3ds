/* KH2-Figuren: der zweite Kern verformt ihre Ecken gleich in den Speicher, aus dem der Grafikchip zeichnet (skin.c). */
#ifndef KH_SKIN_H
#define KH_SKIN_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct KhSkinVert {
    float p[3], n[3], u, v;
    uint8_t rgba[4];
    uint16_t joint[4]; /* absteigend nach Gewicht; joints[k] mit weight[k] == 0 zaehlt nicht */
    float weight[4];
} KhSkinVert;
typedef struct KhSkin KhSkin;

/* Was ein Netz in einer Liste zeichnet */
typedef struct KhSkinDraw {
    const void *verts;       /* KhVtx, im linearen Speicher */
    const uint16_t *indices;
    int count;
    int shadow;              /* auf den Boden gelegt: Punkt + drop * (plane . Punkt), siehe kh.v.pica */
    float drop[4], plane[4];
} KhSkinDraw;

/* Das Licht einer Zeichnung: Farben 0..255 */
typedef struct KhSkinLight {
    int lights, shine;       /* wie viele Lichter; Glanz rechnen */
    float base[3];           /* ohne Licht: die ganze Farbe */
    float dir[4][3], half[4][3], diffuse[4][3], specular[4][3];
    const uint8_t *table;    /* Glanztabelle oder NULL */
} KhSkinLight;

KhSkin *kh_skin_make(const KhSkinVert *verts, int n, const uint16_t *indices, int count, int joints);
void kh_skin_free(KhSkin *s);
void kh_later(void (*call)(void *), void *with); /* aufrufen, sobald keine 3D-Liste mehr darauf zeigt */
int kh_later_waiting(void);
int kh_skin_start(void);     /* der Faden auf Kern 2; 0: nicht da */

void kh_skin_list(int list);     /* ab jetzt gehoert alles zu Liste `list` (0..KH_SKIN_LISTS-1): ihr Speicher beginnt von vorn */
uint32_t kh_skin_round(void);    /* zaehlt die Listen */
void kh_skin_wait(int list);     /* bis alle Netze dieser Liste fertig sind */
/* skin: 4x4 je Gelenk (spaltenweise), clip: 4x4 zeilenweise fertig fuer KhVtx.xyzw. Liefert die Nummer in der Liste oder -1. */
int kh_skin_draw(const KhSkin *s, const float *skin, int joints, const float clip[16], const KhSkinLight *light,
                 const float uv[4], int alpha);
int kh_skin_shadow(int number, const float drop[4], const float plane[4]); /* dasselbe Netz als Schatten; -1: kein Platz */
const KhSkinDraw *kh_skin_get(int list, int number);
extern uint64_t kh_skin_ticks, kh_skin_waited;
extern uint32_t kh_skin_verts;
#define KH_SKIN_LISTS 6
#ifdef __cplusplus
}
#endif
#endif
