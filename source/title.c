/* Titelbild in HD: oben Logo und Uhrturm mit 800 Punkten, unten das Bild unter den Menueknoepfen des Spiels.
 * Die Texturen sind nur da, solange die Titelszene laeuft. */
#include <3ds.h>
#include <stdio.h>
#include <string.h>
#include "gpu.h"
#include "kh3ds.h"
#include "title.h"

#define FILE_NAME "sdmc:/3ds/khdays/kh2/titel.bin"
static C3D_Tex tex[2];
static KhVtx *verts;
static u16 under[256 * 192];
static int loaded, tried, cover, leaving;

static int load(void)
{
    static const u8 order[6] = {0, 1, 2, 2, 1, 3};
    char head[4];
    FILE *f = fopen(FILE_NAME, "rb");
    int ok;
    if (f == NULL) return 0;
    ok = fread(head, 1, 4, f) == 4 && memcmp(head, "KHB1", 4) == 0 && C3D_TexInit(&tex[0], 1024, 256, GPU_RGB8);
    if (ok && !C3D_TexInit(&tex[1], 512, 256, GPU_RGB8)) {
        C3D_TexDelete(&tex[0]);
        ok = 0;
    }
    if (ok) {
        verts = linearAlloc(12 * sizeof(KhVtx));
        ok = verts != NULL && fread(tex[0].data, 1, tex[0].size, f) == tex[0].size && fread(tex[1].data, 1, tex[1].size, f) == tex[1].size
             && fread(under, 1, sizeof(under), f) == sizeof(under);
        if (!ok) {
            linearFree(verts);
            verts = NULL;
            C3D_TexDelete(&tex[0]);
            C3D_TexDelete(&tex[1]);
        }
    }
    fclose(f);
    if (!ok) {
        kh_log("Titelbild in HD: nicht geladen");
        return 0;
    }
    for (int s = 0; s < 2; ++s) {
        C3D_TexSetFilter(&tex[s], s ? GPU_NEAREST : GPU_LINEAR, s ? GPU_NEAREST : GPU_LINEAR); /* unten genau ein Punkt je Bildpunkt */
        C3D_TexFlush(&tex[s]);
        for (int k = 0; k < 6; ++k) {
            const int right = order[k] & 1, down = order[k] >> 1;
            KhVtx *v = &verts[6 * s + k];
            v->x = right ? 256 : 0; /* beim Titel fuellen 256 Punkte auch oben die ganze Breite (gpu.c: fill) */
            v->y = down ? 192 : 0;
            v->z = 0;
            v->w = 1;
            memset(v->rgba, 128, 4);
            v->u = right ? (s ? 320.0f / 512.0f : 800.0f / 1024.0f) : 0;
            v->v = down ? 1.0f - 240.0f / 256.0f : 1.0f;
        }
    }
    GSPGPU_FlushDataCache(verts, 12 * sizeof(KhVtx));
    kh_log("Titelbild in HD geladen");
    return 1;
}

int kh_title_loaded(void) { return loaded; }
const u16 *kh_title_under(void) { return loaded ? under : NULL; }

int kh_title_step(int in_title, int ready, u32 frame)
{
    static u32 since;
    if (in_title && !tried) {
        tried = 1;
        loaded = kh_kh2_hud && load();
    }
    if (!in_title) {
        cover = 0;
        if (loaded && ++leaving > 10) { /* der Grafikchip hat das letzte Bild damit laengst fertig */
            C3D_TexDelete(&tex[0]);
            C3D_TexDelete(&tex[1]);
            linearFree(verts);
            verts = NULL;
            loaded = 0;
        }
        if (!loaded) tried = 0;
        return 0;
    }
    leaving = 0;
    if (!loaded || !ready) {
        cover = 0;
        since = frame;
    } else if (cover < 128) {
        const u32 now = (frame - since) * 4 + 4;
        cover = now > 128 ? 128 : (int)now;
        for (int k = 0; k < 6; ++k) verts[k].rgba[3] = (u8)cover; /* oben: aus dem Bild des Spiels ueberblenden */
        GSPGPU_FlushDataCache(verts, 6 * sizeof(KhVtx));
    }
    return cover;
}

void kh_title_draw(int bottom)
{
    if (loaded && cover > 0) kh_gpu_triangles(&tex[bottom], 0, verts, 6 * bottom, 6);
}
