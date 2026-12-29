#ifndef KH_TITLE_H
#define KH_TITLE_H
/* Titelbild in HD (kh2/titel.bin, tools/title_hd.py): je Bild einmal aufrufen; gibt die Deckung 0 bis 128 zurueck. */
int kh_title_step(int in_title, int ready, u32 frame);
int kh_title_loaded(void);
const u16 *kh_title_under(void); /* das untere Bild mit 256x192 Punkten, fuer die halb durchsichtigen Knoepfe */
void kh_title_draw(int bottom); /* gpu.c: ueber den ganzen Bildschirm */
#endif
