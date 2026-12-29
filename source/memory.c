/* Der Speicher des DS im Heap-Bereich des 3DS, jeweils bei DS-Adresse + 0x08000000. */
#include <3ds.h>
#include <reent.h>
#include <malloc.h>
#include <string.h>
#include "kh3ds.h"

/* libctru: eigener Heap bei 0x08000000 (muss unter 0x09000000 bleiben), Rest fuer GPU und Ton. */
u32 __ctru_heap_size = 0x01000000;
u32 __ctru_linear_heap_size = 0x03000000;
u32 __stacksize__ = 0x40000;

/* Der Rest der Anwendung gehoert dem linearen Speicher: frei bleiben die Bereiche unten (18 MB) und 7 MB fuer Faeden und Dienste. */
extern void __real___system_allocateHeaps(void);
void __wrap___system_allocateHeaps(void);
void __wrap___system_allocateHeaps(void)
{
    const u32 all = (u32)osGetMemRegionFree(MEMREGION_APPLICATION), keep = __ctru_heap_size + (25u << 20);
    if (all > keep + (48u << 20)) {
        u32 size = (all - keep) & ~0xfffffu;
        __ctru_linear_heap_size = size > (80u << 20) ? 80u << 20 : size;
    }
    __real___system_allocateHeaps();
}

/* Grosse Bloecke (Texturen, Bewegungen, ganze Dateien) kommen in den linearen Speicher: im Heap von 16 MB fanden sie nach
 * einer Weile keine Luecke mehr, und Figuren blieben weiss. Kleine Bloecke bleiben, wo sie waren. */
#define LARGE 0x8000u
#define LINEAR(p) ((u32)(p) >= 0x14000000u)
static RecursiveLock linear_lock;
static int lock_ready;
extern void *__real_malloc(size_t n);
extern void __real_free(void *p);
extern void *__real_realloc(void *p, size_t n);
extern void *__real_calloc(size_t n, size_t each);
extern void *__real_linearMemAlign(size_t n, size_t align);
extern void *__real_linearAlloc(size_t n);
extern void __real_linearFree(void *p);
void *__wrap_malloc(size_t n);
void __wrap_free(void *p);
void *__wrap_realloc(void *p, size_t n);
void *__wrap_calloc(size_t n, size_t each);
void *__wrap_linearMemAlign(size_t n, size_t align);
void *__wrap_linearAlloc(size_t n);
void __wrap_linearFree(void *p);

static void hold(void)
{
    if (!lock_ready) { /* der erste Aufruf kommt vor jedem zweiten Faden */
        RecursiveLock_Init(&linear_lock);
        lock_ready = 1;
    }
    RecursiveLock_Lock(&linear_lock);
}

void *__wrap_linearMemAlign(size_t n, size_t align)
{
    void *p;
    hold();
    p = __real_linearMemAlign(n, align);
    RecursiveLock_Unlock(&linear_lock);
    return p;
}

void *__wrap_linearAlloc(size_t n) { return __wrap_linearMemAlign(n, 0x80); }

void __wrap_linearFree(void *p)
{
    if (p == NULL) return;
    hold();
    __real_linearFree(p);
    RecursiveLock_Unlock(&linear_lock);
}

void *__wrap_malloc(size_t n)
{
    void *p = n >= LARGE ? __wrap_linearMemAlign(n, 0x20) : NULL;
    if (p == NULL) p = __real_malloc(n);
    if (p == NULL && n < LARGE && n != 0) p = __wrap_linearMemAlign(n, 0x20);
    return p;
}

void __wrap_free(void *p)
{
    if (LINEAR(p)) __wrap_linearFree(p);
    else __real_free(p);
}

/* Die C-Bibliothek selbst (setvbuf, fclose, getline) holt mit malloc und gibt mit _free_r zurueck: auch dort trennen. */
extern void __real__free_r(struct _reent *r, void *p);
extern void *__real__realloc_r(struct _reent *r, void *p, size_t n);
extern void *__wrap_realloc(void *p, size_t n);

void __wrap__free_r(struct _reent *r, void *p)
{
    if (LINEAR(p)) __wrap_linearFree(p);
    else __real__free_r(r, p);
}

void *__wrap__realloc_r(struct _reent *r, void *p, size_t n)
{
    return LINEAR(p) ? __wrap_realloc(p, n) : __real__realloc_r(r, p, n);
}

void *__wrap_calloc(size_t n, size_t each)
{
    void *p;
    if (each != 0 && n > 0xffffffffu / each) return NULL;
    if (n * each < LARGE) {
        p = __real_calloc(n, each);
        if (p != NULL) return p;
    }
    p = __wrap_malloc(n * each);
    if (p != NULL) memset(p, 0, n * each);
    return p;
}

void *__wrap_realloc(void *p, size_t n)
{
    void *to;
    size_t old;
    if (p == NULL) return __wrap_malloc(n);
    if (!LINEAR(p) && n < LARGE) return __real_realloc(p, n);
    if (n == 0) {
        __wrap_free(p);
        return NULL;
    }
    if (LINEAR(p)) {
        hold();
        old = linearGetSize(p);
        RecursiveLock_Unlock(&linear_lock);
        if (n <= old && n * 2 >= old) return p;
    } else {
        old = malloc_usable_size(p);
    }
    to = __wrap_malloc(n);
    if (to == NULL) return NULL;
    memcpy(to, p, old < n ? old : n);
    __wrap_free(p);
    return to;
}

u8 *khdays_io_host = (u8 *)0x0c000000;
u8 *khdays_io2_host = (u8 *)0x0c100000;

static const struct {
    u32 address, size;
    const char *name;
} regions[] = {
    {0x09ff8000, 0x00008000, "ITCM"},
    {0x0a000000, 0x00400000, "Haupt-RAM"},
    {0x0a7e0000, 0x00004000, "DTCM"},
    {0x0a7ff000, 0x00001000, "Systembereich"},
    {0x0b000000, 0x00008000, "Shared WRAM"},
    {0x0b7f8000, 0x00018000, "ARM7-WRAM"},
    {0x0c000000, 0x00010000, "Register"},
    {0x0c100000, 0x00010000, "Register 2"},
    {0x0d000000, 0x00001000, "Paletten"},
    {0x0e000000, 0x00080000, "VRAM BG A"},
    {0x0e200000, 0x00020000, "VRAM BG B"},
    {0x0e400000, 0x00040000, "VRAM OBJ A"},
    {0x0e600000, 0x00020000, "VRAM OBJ B"},
    {0x0e800000, 0x000a4000, "VRAM LCDC"},
    {0x0f000000, 0x00001000, "OAM"},
    {0x0f100000, 0x00bc0000, "Gegner-Overlays"},
    {0x0fd00000, 0x00010000, "Gegner-Tabellen"},
};

int kh_memory_map(void)
{
    for (unsigned i = 0; i < sizeof(regions) / sizeof(regions[0]); ++i) {
        u32 out;
        const Result r =
            svcControlMemory(&out, regions[i].address, 0, regions[i].size, MEMOP_ALLOC, MEMPERM_READWRITE);
        if (R_FAILED(r)) {
            kh_log("Speicher: %s bei %08lx (%lu KB) fehlgeschlagen: %08lx", regions[i].name, regions[i].address,
                   regions[i].size / 1024, (u32)r);
            return 0;
        }
        memset((void *)regions[i].address, 0, regions[i].size);
    }
    kh_log("Speicher: %u Bereiche angelegt, frei %lu KB, Grafikspeicher %lu KB", (unsigned)(sizeof(regions) / sizeof(regions[0])),
           osGetMemRegionFree(MEMREGION_APPLICATION) / 1024, __ctru_linear_heap_size / 1024);
    return 1;
}
