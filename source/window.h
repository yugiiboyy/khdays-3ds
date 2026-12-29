/* Ersetzt runtime/core/window.h aus khdays-port: Auf dem 3DS sind Verweise des Spiels gewoehnliche 32-Bit-Zeiger.
 * Der DS-Speicher liegt bei DS-Adresse + 0x08000000 (die verlegten Gegner-Overlays bei 0x0f100000). */
#ifndef KHDAYS_WINDOW_H
#define KHDAYS_WINDOW_H

#include <stddef.h>

typedef unsigned int KhdaysRef;

#define KH_DS_LOW 0x01ff8000u
#define KH_ENEMY_DS 0x09000000u
#define KH_ENEMY_HOST 0x0f100000u

/* Eine DS-Adresse als Zeiger; ein Zeiger des 3DS bleibt, wie er ist. */
static inline void *kh_window(KhdaysRef r)
{
    if (r >= KH_DS_LOW && r < 0x08000000u) {
        return (void *)(r + 0x08000000u);
    }
    if (r >= KH_ENEMY_DS && r < 0x09ff8000u) {
        return (void *)(r - KH_ENEMY_DS + KH_ENEMY_HOST);
    }
    return (void *)r;
}
#define KHDAYS_W(reference) kh_window((KhdaysRef)(reference))
#define KHDAYS_REF(host) ((KhdaysRef)(host))

static inline int khdays_game_ram(KhdaysRef r)
{
    return (r >= 0x0a000000u && r < 0x0a400000u) || (r >= 0x02000000u && r < 0x02400000u);
}

typedef void (*khdays_function_pointer)(void);
khdays_function_pointer khdays_function(KhdaysRef reference); /* overlays.c */
#define KHDAYS_FN(reference) khdays_function((KhdaysRef)(reference))

#endif
