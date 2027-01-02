#ifndef KH_FAST2D_H
#define KH_FAST2D_H
/* Schneller Zeichner fuer die 2D-Werke des DS. Ergebnis sind Ebenen, die der Grafikchip zusammensetzt:
 *   back   256x192 RGB5A1: das Bild ohne 3D (bzw. was unter dem 3D liegt)
 *   front  256x192 RGBA8, vormultipliziert: was ueber dem 3D liegt; Ergebnis = front + (1 - front.a) * darunter
 * Die Gesamthelligkeit (MASTER_BRIGHT) kommt erst danach. */
#include "../build/port/gpu/gpu2d.h"

struct KhHud;
typedef struct Kh2dResult {
    int has3d;          /* front ist gueltig, das 3D gehoert dazwischen */
    int blend3d;        /* halbdurchsichtiges 3D mischt mit dem Hintergrund (BLDCNT) */
    int hofs3d;         /* waagerechte Verschiebung des 3D, -256..255 */
    uint16_t bright;    /* MASTER_BRIGHT */
    int movie;          /* ein Film des DS (MobiClip): neben dem Bild bleibt es schwarz */
} Kh2dResult;

void kh_2d_engine(const KhdaysGpuInput *in, KhdaysGpu2dState *state, int engine, uint16_t *back, uint32_t *front,
                  Kh2dResult *result, const struct KhHud *hud, int blue, uint16_t *label);
extern const uint16_t *kh_2d_objects_only; /* Titel: Ebene 1 durch dieses Bild ersetzen und alles ausser den Objekten durchsichtig, darunter liegt das HD-Bild */
#endif
