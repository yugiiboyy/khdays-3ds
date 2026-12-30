#ifndef KH_HUD_H
#define KH_HUD_H
/* Kommandomenue und Lebensleiste nach Kingdom Hearts II ueber dem 3D (hud.c). */
#include "../build/port/gpu/gpu2d.h"

#define KH_LABEL_W 96
#define KH_LABEL_H 112 /* die unteren Zeilen des DS-Bildes, ab 80 */

typedef struct KhHud {
    int deck;       /* 0: nicht ersetzt; sonst die erste Zeile des DS-Bildes, die dem Menue gehoert */
    int title;      /* das fertige Titelbild: oben den ganzen Schirm fuellen */
    int gauge;      /* die Lebensleiste wird ersetzt */
    int hold;       /* das Menue wechselt gerade: Rahmen und Woerter bleiben fuer dieses Bild die alten */
    int mode, rows, first, selected, battle;
    int count[6];   /* Vorrat je Zeile, -1 ohne */
    int hp, max, limit, mp, mp_max;
    int menu;       /* 1 Hauptmenue, 2 Berichte/Holo-Missionen, 3 Frage: ersetzt die 2D-Ebenen oben */
    int blue;       /* die Menues sind geladen: ihr Rot wird das Blau aus KH2 */
    int over;       /* Zeilen des Game-Over-Menues, 0 keines */
    int entry, locked, day, munny, hearts, level;
    int save;       /* Speichermenue: 1 Auswahl, 2 Plaetze */
    int load;       /* darin: Laden statt Speichern */
    int guest;      /* darin: ein vierter Eintrag, das Gastspiel des Missionsmodus */
    int slot, ask, note; /* darin: gewaehlter Platz, Rueckfrage (1 Titel, 2 ueberschreiben, 3 loeschen, 4 Funk), Meldung */
    int prompt;     /* Game Over: Vereinfachen wird angeboten; 2: die Rueckfrage */
} KhHud;

typedef struct KhSaveSlot { int state, day, munny, seconds; } KhSaveSlot; /* 0 leer, 1 Spielstand, 2 beschaedigt */
extern KhSaveSlot kh_save_slots[4]; /* 3: das laufende Spiel (savepoint.c) */
void kh_hud_place(int here);            /* den Ortsnamen von der Karte unten merken */
extern uint32_t kh_hud_tick;
extern int kh_kh2_hud; /* optionen.txt */
void kh_hud_take(KhHud *hud, const KhdaysGpuInput *in); /* Zustand des Spiels fuer dieses Bild */
void kh_hud_back(const KhHud *hud); /* vor dem 3D */
void kh_hud_draw(const KhHud *hud, const uint16_t *label, int fresh);
extern int kh_fps_hide;
extern int kh_show_fps;       /* optionen.txt */
extern int kh_fps, kh_fps_3d; /* Bilder und neue 3D-Bilder der letzten Sekunde (display.c) */
void kh_hud_fps(void);        /* klein oben rechts auf dem Touchscreen */
#endif
