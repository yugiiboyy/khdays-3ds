#ifndef KH_SLOTS_H
#define KH_SLOTS_H
/* Speicher- und Lademenue nach KH2 (ask.c) und die Menueklaenge (tones.c) */
enum { KH_SLOTS_PORTAL, KH_SLOTS_SAVE, KH_SLOTS_LOAD, KH_SLOTS_MISSION }; /* MISSION: Laden mit Gastspiel (3) */
enum { KH_SLOTS_NONE = -3, KH_SLOTS_TITLE = -2, KH_SLOTS_BACK = -1 }; /* NONE: geht gerade nicht, das Spiel zeigt sein eigenes */
int kh_slots_menu(int kind, int slot, int *saved);
enum { KH_TON_MOVE, KH_TON_OK, KH_TON_BACK, KH_TON_NO, KH_TON_OPEN, KH_TON_SAVED, KH_TONES };
void kh_menu_sound(int which);
#endif
