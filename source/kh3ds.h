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
/* leave.c */
extern volatile int kh_leaving;
struct Thread_tag *kh_thread(const char *name, void (*run)(void *), void *wake, unsigned stack, int priority, int core); /* wake: LightEvent */
void kh_leave_init(void);
void kh_leave(void) __attribute__((noreturn));
void kh_leave_hard(void) __attribute__((noreturn));
int kh_english(void); /* services.c: 1, wenn die eigenen Menues englisch sind */
#endif
