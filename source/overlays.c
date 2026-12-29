/* Module des Spiels: Startwerte einsetzen und Funktionsadressen des DS auf die uebersetzten Funktionen umlenken. */
#include <string.h>
#include "../build/port/runtime/core/enemy_overlays.h"
#include "../build/port/runtime/core/rom.h"
#include "../build/port/runtime/core/window.h"
#include "../compat/khdi.h"
#include "kh3ds.h"

#define MAX_OVERLAYS 400

typedef struct { unsigned address; int module; unsigned size; void (*native)(void); } KhdaysDsFunction;
extern const KhdaysDsFunction khdays_ds_functions[];
extern const unsigned khdays_ds_function_count;

typedef struct { void (**slot)(void); int overlay; void (*function)(void); } OverlayCall;
extern const OverlayCall kh_ovcall_table[];

extern const struct khdays_data_init __start_khdi[], __stop_khdi[];

static struct { u32 start, end; u32 sinit, sinit_end; u32 loaded; int ended; } overlays[MAX_OVERLAYS]; /* DS-Adressen */
static int count;
static u32 loads;

/* Zeiger auf den Platz -> Adresse, unter der ds_functions.c die Funktion fuehrt */
static u32 listed(u32 a)
{
    if (a >= KH_ENEMY_HOST && a < 0x0fd00000u) {
        return a - KH_ENEMY_HOST + KH_ENEMY_DS;
    }
    return a >= 0x09ff8000u && a < 0x0b000000u ? a - 0x08000000u : a;
}

static void read_table(void)
{
    u32 at, size, e[8];
    memcpy(&at, khdays_rom_header() + 0x50, 4);
    memcpy(&size, khdays_rom_header() + 0x54, 4);
    for (u32 o = 0; o + 32 <= size; o += 32) {
        khdays_rom_read(at + o, (u8 *)e, sizeof(e));
        if (e[0] < MAX_OVERLAYS) {
            overlays[e[0]].start = listed(e[1]);
            overlays[e[0]].end = listed(e[1]) + e[2] + e[3];
            overlays[e[0]].sinit = e[4];
            overlays[e[0]].sinit_end = e[5];
            if ((int)e[0] >= count) {
                count = (int)e[0] + 1;
            }
        }
    }
}

static int overlay_at(u32 address)
{
    int best = -1;
    for (int n = 0; n < count; ++n) {
        if (overlays[n].loaded && overlays[n].start <= address && address < overlays[n].end &&
            (best < 0 || overlays[n].loaded > overlays[best].loaded)) {
            best = n;
        }
    }
    return best;
}

static khdays_function_pointer native_at(u32 address)
{
    unsigned lo = 0, hi = khdays_ds_function_count;
    address &= ~1u;
    while (lo < hi) {
        const unsigned mid = (lo + hi) / 2;
        if (khdays_ds_functions[mid].address < address) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    for (; lo < khdays_ds_function_count && khdays_ds_functions[lo].address == address; ++lo) {
        const KhdaysDsFunction *f = &khdays_ds_functions[lo];
        if (f->module < 0 || overlay_at(address) == f->module) {
            return f->native;
        }
    }
    for (int n = KHDAYS_ENEMY_OVERLAY_FIRST; n <= KHDAYS_ENEMY_OVERLAY_LAST && n < count; ++n) {
        const u32 home = khdays_rom_overlay_home(n);
        if (home != 0 && overlays[n].loaded && home <= address &&
            address < home + (overlays[n].end - overlays[n].start)) {
            return native_at(overlays[n].start + (address - home));
        }
    }
    return NULL;
}

static int ds_code(u32 r)
{
    return (r >= KH_DS_LOW && r < 0x02400000u) || (r >= KH_ENEMY_DS && r < 0x09c00000u) ||
           (r >= 0x09ff8000u && r < 0x0a400000u) || (r >= KH_ENEMY_HOST && r < 0x0fd00000u);
}

khdays_function_pointer khdays_function(KhdaysRef r)
{
    khdays_function_pointer f;
    if (!ds_code(r)) {
        return (khdays_function_pointer)r;
    }
    f = native_at(listed(r));
    if (f == NULL) {
        kh_fatal("Funktion %08x ist nicht uebersetzt (Overlay dort: %d)", r, overlay_at(listed(r)));
    }
    return f;
}

/* Eine Liste von Funktionszeigern im geladenen Abbild; mit `count` 0 bis zur ersten Null. */
void kh_translate_list(u32 *list, u32 n)
{
    for (u32 i = 0; n == 0 ? list[i] != 0 : i < n; ++i) {
        if (list[i] != 0 && ds_code(list[i])) {
            list[i] = (u32)khdays_function(list[i]);
        }
    }
}

void khdays_data_init(int module)
{
    if (count == 0) {
        read_table();
    }
    if (module >= 0 && module < count) {
        for (int n = 0; n < count; ++n) {
            if (n != module && overlays[n].loaded && overlays[n].start < overlays[module].end &&
                overlays[module].start < overlays[n].end) {
                overlays[n].loaded = 0;
            }
        }
        overlays[module].loaded = ++loads;
        overlays[module].ended = 0;
        if (module == 107) {
            memset(KHDAYS_W(KHDAYS_ENEMY_HANDLERS), 0, KHDAYS_ENEMY_SLOTS_END - KHDAYS_ENEMY_HANDLERS);
        }
        for (const OverlayCall *c = kh_ovcall_table; c->slot != NULL; ++c) {
            if (c->overlay == module) {
                *c->slot = c->function;
            }
        }
        kh_log("Overlay %d geladen (%08x)", module, overlays[module].start);
    }
    for (const struct khdays_data_init *e = __start_khdi; e < __stop_khdi; ++e) {
        if (e->module == module) {
            memcpy(e->address, e->init, e->size);
        }
    }
    if (module >= 0 && module < count && overlays[module].sinit_end > overlays[module].sinit) {
        kh_translate_list((u32 *)overlays[module].sinit, (overlays[module].sinit_end - overlays[module].sinit) / 4);
    }
}

void khdays_overlay_ended(int id)
{
    if (id >= 0 && id < count) {
        overlays[id].ended = 1;
    }
}

int khdays_overlay_loaded(int id) { return id >= 0 && id < count && overlays[id].loaded != 0 && !overlays[id].ended; }

void kh_overlays_reset(void)
{
    for (int n = 0; n < count; ++n) {
        overlays[n].loaded = 0;
    }
}

void kh_ovcall_unloaded(void) { kh_fatal("Aufruf in ein nicht geladenes Overlay (von %p)", __builtin_return_address(0)); }
