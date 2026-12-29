#ifndef KH3DS_H
#define KH3DS_H
/* Gemeinsames der 3DS-Laufzeit. */
#include <stdarg.h>
void kh_log(const char *format, ...) __attribute__((format(printf, 1, 2)));
__attribute__((noreturn)) void kh_fatal(const char *format, ...) __attribute__((format(printf, 1, 2)));
int kh_memory_map(void);          /* memory.c */
void kh_module_loaded(int module); /* overlays.c: Startwerte und Funktionszeiger eines Moduls */
void kh_overlays_reset(void);
void kh_display_init(void);
void kh_input_scan(void);
void kh_sound_init(void);         /* sound.c */
void kh_sound_reset(void);
void kh_sound_hold(int on);        /* der Ton des Spiels steht (HD-Video) */
int kh_sound_output(void);         /* ndsp laeuft */
void kh_run_game(void *reset); /* start.c */
#endif
