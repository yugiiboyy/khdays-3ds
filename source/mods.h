/* KH2-Modelle: Bindeglied zwischen dem Modellsystem aus khdays-port und dem 3DS. */
#ifndef KH_MODS_H
#define KH_MODS_H
#include <stdint.h>
#include <citro3d.h>
extern int kh_kh2_models; /* optionen.txt: kh2_modelle */
void kh_mods_init(void);
C3D_Tex *kh_mods_texture(int id); /* eine Textur der Modelle, oder NULL */
#endif
