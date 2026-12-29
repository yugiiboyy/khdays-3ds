/* Dienste, die die uebernommenen Teile erwarten: Heaps, Spielstand, Einstellungen, Fehlerstopps.
 * Ton, Funk und die Zusaetze des PC-Ports sind hier noch Platzhalter. */
#include <stdarg.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "../build/port/gfx/g3d.h"
#include "../build/port/hal/hal.h"
#include "../build/port/runtime/core/window.h"
#include "../build/port/runtime/net/net_session.h"
#include "kh3ds.h"

/* --- Fehlerstopps und Protokoll --- */
void khdays_hal_unimplemented(const char *what) { kh_fatal("Noch nicht umgesetzt: %s", what); }
void khdays_abi_gap(const char *what) { kh_fatal("Offener Aufruf: %s", what); }
int khdays_log_on(void) { return 1; }
void khdays_log(const char *format, ...)
{
    char line[200];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    kh_log("%s", line);
}
void khdays_diag_callers(char *out, int size, int skip) { (void)skip; if (size > 0) out[0] = 0; }
const char *khdays_diag_function_at(const void *address) { (void)address; return "?"; }
int khdays_timing_on(void) { return 0; }
void khdays_timing_access(int kind, khdays_uptr site) { (void)kind; (void)site; }
void khdays_timing_alarm(void) {}
void khdays_timing_countup(void) {}
void khdays_timing_flip(int outside) { (void)outside; }
void khdays_trace_script(void *st, void *entry) { (void)st; (void)entry; }

void khdays_check_update(int fn, int next)
{
    /* der uebersetzte Code liegt zwischen 0x00100000 und dem DS-Speicher */
    if (next != 0 && next != -1 && next != -2 && ((u32)next < 0x00100000u || (u32)next >= KH_DS_LOW)) {
        kh_fatal("Objekt-Update %08x gab %08x zurueck, das ist keine Funktion", (u32)fn, (u32)next);
    }
}

static int rom_r9, rom_r9_known;
void khdays_rom_r9_unknown(void) { rom_r9_known = 0; }
void khdays_rom_r9_set(int value) { rom_r9 = value; rom_r9_known = 1; }
int khdays_rom_r9(const char *reader)
{
    if (!rom_r9_known) {
        khdays_abi_gap(reader);
    }
    return rom_r9;
}

/* --- Speicher des Spiels: vorerst wie auf dem DS --- */
extern void *NNS_FndCreateExpHeapEx(void *start, unsigned int size, unsigned short option);
extern void *NNS_FndAllocFromDefaultExpHeapEx(unsigned int size, int align);
extern void *OS_AllocFromArenaLo(int arena, unsigned int size, unsigned int align);
int khdays_game_ram_ref(unsigned int r) { return !(r >= 0x04000000u && r < 0x05000000u) && !(r >= 0x0c000000u && r < 0x0d000000u); }
void *khdays_game_heap(int which, u32 size)
{
    void *const heap = NNS_FndCreateExpHeapEx(OS_AllocFromArenaLo(0, size, 0x10), size, 0);
    kh_log("Heap %d: %u KB bei %p", which, size / 1024, heap);
    return heap;
}
void khdays_game_heap_failed(void *heap, unsigned int size) { kh_log("Heap %p: kein Platz fuer %u Bytes", heap, size); }
void khdays_game_heap_recreated(void *heap) { (void)heap; }
void *khdays_header_alloc(unsigned int size) { return NNS_FndAllocFromDefaultExpHeapEx(size, 4); }
void *khdays_header_heap_of(void *heap, void *block) { (void)block; return heap; }
void khdays_handle_check(unsigned int handle, unsigned int base)
{
    if (base < 0x0a000000u || base >= 0x0a400000u) {
        kh_fatal("Archivkopf %08x (Kennung %08x) liegt ausserhalb des Haupt-RAMs", base, handle);
    }
}
void *khdays_res_cache_table(int n) { return n == 0 ? *(void **)KHDAYS_W(0x0204bbfc + 8) : NULL; }
void *khdays_res_cache_grow(void) { return NULL; }

/* --- Dateien und Spielstand --- */
#define FOLDER "sdmc:/3ds/khdays"
const char *khdays_host_user_folder(void) { return FOLDER; }
long khdays_host_read_file(const char *path, void *data, size_t room)
{
    FILE *f = fopen(path, "rb");
    long n = -1;
    if (f != NULL) {
        n = (long)fread(data, 1, room, f);
        fclose(f);
    }
    return n;
}
/* erst daneben schreiben, dann tauschen; der vorige Stand bleibt als .bak */
int khdays_host_write_file_atomic(const char *path, const void *data, size_t size)
{
    char fresh[128], kept[128];
    FILE *f;
    int ok;
    snprintf(fresh, sizeof(fresh), "%s.neu", path);
    snprintf(kept, sizeof(kept), "%s.bak", path);
    f = fopen(fresh, "wb");
    if (f == NULL) {
        return 0;
    }
    ok = fwrite(data, 1, size, f) == size;
    ok = fclose(f) == 0 && ok;
    if (!ok) {
        return 0;
    }
    remove(kept);
    rename(path, kept);
    return rename(fresh, path) == 0;
}
static u8 *chip;
static u32 chip_size;
void khdays_slots_attach(u8 *c, u32 size, const char *folder) { (void)folder; chip = c; chip_size = size; }
u8 *khdays_slots_byte(u32 offset, int writing, u32 *at)
{
    (void)writing;
    *at = offset;
    return chip != NULL && offset < chip_size ? chip + offset : NULL;
}
int khdays_slots_changed(void) { return 0; }
int khdays_slots_commit(void) { return 1; }
u32 khdays_slots_highest_counter(void) { return 0; }
int khdays_slots_next_written(void) { return -1; }
void khdays_saveworld_attach(const char *folder, u32 highest) { (void)folder; (void)highest; }
void khdays_saveworld_saved(u32 counter) { (void)counter; }
void khdays_scripts_saved(void) {}
void khdays_missions_saved(int file) { (void)file; }

/* --- Einstellungen --- */
int khdays_settings_game_language(void) { return 3; } /* DS-Zaehlung: 3 = Deutsch */
void khdays_settings_nickname(char *name, int size) { snprintf(name, (size_t)size, "Roxas"); }
int khdays_host_player_name(const char *nickname, unsigned short *name, int room)
{
    int n = 0;
    for (; n < room && nickname[n] != 0; ++n) {
        name[n] = (unsigned char)nickname[n];
    }
    return n;
}
void khdays_host_local_time(int *hour, int *minute, int *second)
{
    const time_t now = time(NULL);
    const struct tm *t = localtime(&now);
    *hour = t->tm_hour;
    *minute = t->tm_min;
    *second = t->tm_sec;
}
void khdays_language_scene_ending(void) {}

/* --- Ton: noch stumm (arm7.c nimmt die Befehlslisten dann als erledigt) --- */
void khdays_sound_movie_channels(u32 mask) { (void)mask; }
void khdays_sound_player_assigned(int a, int b) { (void)a; (void)b; }
void khdays_sound_sequence_requested(void) {}
void khdays_sound_stream_requested(int n) { (void)n; }
void khdays_sound_sequence_started(int p, int kind, int number, int entry, u32 tag) { (void)p; (void)kind; (void)number; (void)entry; (void)tag; }
void khdays_sound_wave_archive_loaded(int n, const void *address) { (void)n; (void)address; }
void khdays_sound_stream_prepared(int player, int number, int channels, const u8 *channel, u32 ring, u32 ring_bytes,
                                  const void *header, u32 file_at, int in_memory, u32 top, u32 bottom, u32 start, int mono)
{
    (void)player; (void)number; (void)channels; (void)channel; (void)ring; (void)ring_bytes; (void)header;
    (void)file_at; (void)in_memory; (void)top; (void)bottom; (void)start; (void)mono;
}

/* --- Funk: kein Mehrspieler --- */
void khdays_net_accept(unsigned int aid, int accepted) { (void)aid; (void)accepted; }
int khdays_net_begin(void) { return 0; }
void khdays_net_end(void) {}
void khdays_net_entry(int open) { (void)open; }
int khdays_net_host(unsigned int g, const void *info, unsigned int size, unsigned int max) { (void)g; (void)info; (void)size; (void)max; return 0; }
void khdays_net_id(unsigned char *id) { memset(id, 0, 6); }
int khdays_net_join(const unsigned char *id, const void *ssid, unsigned int size) { (void)id; (void)ssid; (void)size; return 0; }
void khdays_net_join_records(unsigned int port, unsigned int up_to) { (void)port; (void)up_to; }
void khdays_net_leave(void) {}
int khdays_net_link_level(void) { return 0; }
int khdays_net_next(KhdaysNetEvent *e, void *data, unsigned int room, unsigned int frame) { (void)e; (void)data; (void)room; (void)frame; return 0; }
void khdays_net_owe(const KhdaysNetOwed *owed) { (void)owed; }
int khdays_net_owed_count(void) { return 0; }
int khdays_net_pending(void) { return 0; }
void khdays_net_scan(unsigned int g, int on) { (void)g; (void)on; }
int khdays_net_send(unsigned int d, unsigned int port, const void *data, unsigned int size) { (void)d; (void)port; (void)data; (void)size; return 0; }
int khdays_net_take_owed(KhdaysNetOwed *owed) { (void)owed; return 0; }
void khdays_net_trace(const char *what, unsigned int a, unsigned int b) { (void)what; (void)a; (void)b; }

/* --- Zusaetze des PC-Ports, hier ohne Wirkung --- */
void khdays_shadow_camera(const int32_t p[16], const int32_t c[12]) { (void)p; (void)c; }
int khdays_shadow_finish(KhdaysG3dList *list) { (void)list; return 0; }
void khdays_shadow_record(const KhdaysG3dList *list) { (void)list; }
void khdays_shadow_reset(void) {}
void khdays_character_bind_enemy(const void *a) { (void)a; }
void khdays_character_caster_begin(const void *a) { (void)a; }
void khdays_character_caster_end(void) {}
void khdays_character_forget_enemy(const void *a) { (void)a; }
void khdays_character_object_begin(const void *a) { (void)a; }
void khdays_character_object_end(void) {}
/* khdays_character_shadow: mods.c */
void khdays_texture_banks_file(void *file) { (void)file; }
int khdays_texture_banks_open(void) { return 0; }
void khdays_texture_banks_close(void *file, void *tex, int allocated) { (void)file; (void)tex; (void)allocated; }
u32 khdays_texture_banks_tag_pltt(const void *file, u32 pltt) { (void)file; return pltt; }

/* Schrift: die Masse der DS-Schrift, wie khdays-port (port/ui/text.c) ohne HD-Schrift antwortet */
u32 khdays_ui_text_copy_owner(const void *s, const void *d, u32 n) { (void)s; (void)d; (void)n; return 0; }
int khdays_ui_text_round(double v) { return (int)lround(v + copysign(1e-9, v)); }
int khdays_ui_text_crawl_advance(double advance) { return khdays_ui_text_round(advance); }
/* Jeder neue Buchstabe im Textfenster: der Mund einer KH2-Figur bewegt sich (models.cpp, play_face) */
void khdays_ui_text_crawl_begin(const void *c, const void *t, int i, int x, int y, double k)
{
    extern void khdays_models_dialogue_typed(void);
    static const void *context, *text;
    static int index = -1;
    if (c != context || t != text || i != index) khdays_models_dialogue_typed();
    context = c;
    text = t;
    index = i;
    (void)x; (void)y; (void)k;
}

/* Wer spricht: die Nummer des Bildes im Textfenster, -1 wenn es zu ist (wie prepare.py aus khdays-port) */
extern void khdays_models_dialogue_speaker(int portrait);
extern void __real_Ov002_SceneApplyPanelRequest(int *request);
extern void *__real_Ov002_SceneClosePanelStep(void);
void __wrap_Ov002_SceneApplyPanelRequest(int *request)
{
    khdays_models_dialogue_speaker(request[5]);
    __real_Ov002_SceneApplyPanelRequest(request);
}
void *__wrap_Ov002_SceneClosePanelStep(void)
{
    void *const next = __real_Ov002_SceneClosePanelStep();
    if (next != NULL) khdays_models_dialogue_speaker(-1);
    return next;
}
void khdays_ui_text_crawl_font(const void *font) { (void)font; }
int khdays_ui_text_extent(const void *f, int g, int left, int width, int advance) { (void)f; (void)g; (void)left; (void)width; return advance; }
double khdays_ui_text_extent_f(const void *f, int g, int left, int width, int advance) { (void)f; (void)g; (void)left; (void)width; return advance; }
void khdays_ui_text_fit_begin(const void *f, double a, double b, double c, double d) { (void)f; (void)a; (void)b; (void)c; (void)d; }
void khdays_ui_text_fit_end(void) {}
double khdays_ui_text_fit_width(const void *f, int layout, double *offset) { (void)f; (void)layout; (void)offset; return 0; }
int khdays_ui_text_ink(const void *f, int g, int w, int h, int ink, double *bounds) { (void)f; (void)g; (void)w; (void)h; bounds[0] = 0; bounds[1] = ink; return 0; }
int khdays_ui_text_kerning(const void *f, int l, int r) { (void)f; (void)l; (void)r; return 0; }
double khdays_ui_text_kerning_f(const void *f, int l, int r) { (void)f; (void)l; (void)r; return 0; }
void khdays_ui_text_layout_actual(int token) { (void)token; }
int khdays_ui_text_layout_begin(void) { return 0; }
void khdays_ui_text_layout_end(int token) { (void)token; }
double khdays_ui_text_layout_x(double x) { return x; }
double khdays_ui_text_layout_y(double y) { return y; }
int khdays_ui_text_metric(const void *f, int g, int field, int fallback) { (void)f; (void)g; (void)field; return fallback; }
double khdays_ui_text_metric_f(const void *f, int g, int field, double fallback) { (void)f; (void)g; (void)field; return fallback; }
int khdays_ui_text_numeric(const void *f, int layout) { (void)f; (void)layout; return 0; }
double khdays_ui_text_pen_x(int x) { return x; }
void khdays_ui_text_position(const void *f, double x, double y) { (void)f; (void)x; (void)y; }
