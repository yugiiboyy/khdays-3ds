#ifndef KH_HDTEXT_H
#define KH_HDTEXT_H
/* Text des Spiels mit den Zeichen aus KH2 in Bildschirmgroesse (kh2/text.bin, tools/kh2_text.py). Gemerkt wird jeder Buchstabe,
 * den das Spiel in eine Textflaeche zeichnet. Ersetzt wird er nur, wenn der Videospeicher ihn genau so zeigt. */
#include <stdint.h>
typedef struct KhLetter {
    int16_t x, y;          /* DS-Bildpunkte: Wortanfang und Oberkante der Zelle */
    int16_t pen;           /* von dort, in 1/16 Bildpunkten */
    uint16_t glyph;
    uint8_t layer, label;  /* label: gehoert zum Kommandomenue (hud.c) */
    uint16_t colour, under; /* wie die Ebenen in fast2d.c, 0 durchsichtig */
    uint16_t total, seen, effect;
    uint8_t rgba[4];
} KhLetter;
#define KH_LETTERS 640
typedef struct KhLetters {
    int n;
    KhLetter l[KH_LETTERS];
} KhLetters;
extern int kh_hd_text; /* optionen.txt: 0 aus */
extern KhLetters kh_letters[2];       /* gehoert dem 2D-Kern */
extern KhLetters kh_letters_shown[2]; /* zum gezeigten Bild; gehoert dem Hauptkern */
void kh_text_show(int engine);        /* der 2D-Kern ist fertig: uebernehmen */
extern uint16_t kh_letter_at[192][256]; /* Nummer + 1 des Buchstabens, dem der Punkt gehoert */
extern uint8_t kh_letter_row[192];
/* 2D-Kern, je Werk: Beginn, sichtbare Kacheln der Textebenen, Auswertung */
void kh_text_begin(int engine);
void kh_text_tile(int layer, const uint8_t *tile, int x, int y, const uint16_t *palette);
void kh_text_place(int engine, int deck);
/* Grafikkern: die Buchstaben eines Werks ueber das Bild */
void kh_text_draw(int engine);
int kh_text_quad(const KhLetter *l, float x, float y, float out[8]); /* x0 y0 x1 y1 u0 v0 u1 v1; 0: nichts */
void *kh_text_texture(void);
#endif
