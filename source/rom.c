/* Das Spielmodul: die eigene .nds-Datei des Spielers auf der SD-Karte. Die Overlay-Tabelle wird mit den
 * Adressen des 3DS ausgeliefert, damit das SDK die Overlays gleich an den richtigen Platz laedt. */
#include <3ds.h>
#include <fcntl.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../build/port/runtime/core/enemy_overlays.h"
#include "../build/port/runtime/core/rom.h"
#include "../build/port/runtime/core/window.h"
#include "kh3ds.h"

#define ROM_PATH "sdmc:/3ds/khdays/days.nds"

static int rom = -1;
static u8 header[0x200];
static int us_card;
static u8 *table; /* die Overlay-Tabelle, umgerechnet */
static u32 table_at, table_size;
static u32 homes[KHDAYS_ENEMY_OVERLAY_LAST + 1];

/* Zwischenspeicher: das Spiel liest seine Musik in kleinen Stuecken abwechselnd mit anderem, und jeder Zugriff auf
 * die SD-Karte kostet Millisekunden. */
#define BLOCK 0x8000u
#define BLOCKS 96
static u8 *cache;
static u32 cache_at[BLOCKS], cache_used[BLOCKS], cache_clock;
static u32 reads, misses;
static u64 read_ticks;

static void card_read(u32 offset, void *destination, u32 size)
{
    const u64 began = svcGetSystemTick();
    const long got = lseek(rom, (off_t)offset, SEEK_SET) < 0 ? -1 : (long)read(rom, destination, size);
    read_ticks += svcGetSystemTick() - began;
    ++misses;
    if (got < 0) {
        kh_fatal("ROM: Lesen bei %08lx (%lu Bytes) fehlgeschlagen", offset, size);
    }
    if ((u32)got < size) {
        memset((u8 *)destination + got, 0xff, size - (u32)got); /* hinter dem Ende, wie ein leeres Modul */
    }
}

static const u8 *cached(u32 block)
{
    int oldest = 0;
    for (int i = 0; i < BLOCKS; ++i) {
        if (cache_at[i] == block + 1) {
            cache_used[i] = ++cache_clock;
            return cache + (u32)i * BLOCK;
        }
        oldest = cache_used[i] < cache_used[oldest] ? i : oldest;
    }
    cache_at[oldest] = 0;
    card_read(block * BLOCK, cache + (u32)oldest * BLOCK, BLOCK);
    cache_at[oldest] = block + 1;
    cache_used[oldest] = ++cache_clock;
    return cache + (u32)oldest * BLOCK;
}

static void raw_read(u32 offset, void *destination, u32 size)
{
    u8 *to = destination;
    ++reads;
    if (cache == NULL && (cache = linearMemAlign(BLOCKS * BLOCK, 0x1000)) == NULL) {
        kh_fatal("Kein Speicher fuer den ROM-Zwischenspeicher");
    }
    while (size != 0) {
        const u32 at = offset % BLOCK;
        u32 n = BLOCK - at;
        if (at == 0 && size >= 4 * BLOCK) { /* grosse Stuecke direkt */
            n = size - size % BLOCK;
            card_read(offset, to, n);
        } else {
            n = n > size ? size : n;
            memcpy(to, cached(offset / BLOCK) + at, n);
        }
        to += n;
        offset += n;
        size -= n;
    }
}

void kh_rom_report(void)
{
    kh_log("Modul: %lu Lesewuensche, %lu Zugriffe auf die SD-Karte, %.0f ms", reads, misses,
           (double)read_ticks / CPU_TICKS_PER_MSEC);
    reads = misses = 0;
    read_ticks = 0;
}

static u32 host(u32 a) { return (u32)KHDAYS_W(a); }

int khdays_rom_init(void)
{
    rom = open(ROM_PATH, O_RDONLY);
    if (rom < 0) {
        kh_log("Spiel nicht gefunden: " ROM_PATH);
        return 0;
    }
    raw_read(0, header, sizeof(header));
    us_card = memcmp(header + 12, "YKGE", 4) == 0 && header[0x1e] == 0;
    if (!us_card && memcmp(header + 12, "YKGP", 4) != 0) {
        kh_log("Falsches Spiel (%.4s): noetig ist die EU-Version YKGP oder die US-Version YKGE", header + 12);
        return 0;
    }
    kh_log("Spiel: %.4s", header + 12);
    memcpy(&table_at, header + 0x50, 4);
    memcpy(&table_size, header + 0x54, 4);
    table = malloc(table_size);
    if (table == NULL) {
        return 0;
    }
    raw_read(table_at, table, table_size);
    for (u32 at = 0; at + 32 <= table_size; at += 32) {
        u32 *e = (u32 *)(table + at);
        if (us_card) { /* die US-Fassung ist dasselbe Programm, nur 0x20 tiefer (rom.h) */
            e[1] += KHDAYS_US_SHIFT;
            if (e[4] != 0) e[4] += KHDAYS_US_SHIFT;
            if (e[5] != 0) e[5] += KHDAYS_US_SHIFT;
        }
        const u32 id = e[0], home = e[1];
        u32 place = home;
        if (id >= KHDAYS_ENEMY_OVERLAY_FIRST && id <= KHDAYS_ENEMY_OVERLAY_LAST) {
            homes[id] = home;
            place = KHDAYS_ENEMY_OVERLAYS + (id - KHDAYS_ENEMY_OVERLAY_FIRST) * KHDAYS_ENEMY_OVERLAY_SPAN;
        }
        e[1] = host(place);
        e[4] = e[4] != 0 ? host(e[4] - home + place) : 0;
        e[5] = e[5] != 0 ? host(e[5] - home + place) : 0;
    }
    return 1;
}

/* --- Dateinamen (fuer die KH2-Modelle: welches Modell das Spiel gerade zeichnet) --- */
typedef struct File { u32 top, bottom; u16 folder; u16 name; } File; /* name: Stelle im Verzeichnis */
typedef struct Folder { u16 parent; u32 name; } Folder;
static u8 *fnt;
static File *files;
static Folder *folders;
static u32 nfiles, nfolders;

static u16 le16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }
static u32 le32(const u8 *p) { return le16(p) | (u32)le16(p + 2) << 16; }

static int read_names(void)
{
    const u32 fnt_at = le32(header + 0x40), fnt_size = le32(header + 0x44), fat_at = le32(header + 0x48),
              fat_size = le32(header + 0x4c);
    u8 *fat;
    if (files != NULL) {
        return 1;
    }
    fnt = malloc(fnt_size);
    fat = malloc(fat_size);
    nfiles = fat_size / 8;
    files = calloc(nfiles, sizeof(File));
    if (fnt == NULL || fat == NULL || files == NULL) {
        kh_fatal("Kein Speicher fuer die Dateinamen");
    }
    raw_read(fnt_at, fnt, fnt_size);
    raw_read(fat_at, fat, fat_size);
    nfolders = le16(fnt + 6);
    folders = calloc(nfolders, sizeof(Folder));
    for (u32 i = 0; i < nfiles; ++i) {
        files[i].top = le32(fat + 8 * i);
        files[i].bottom = le32(fat + 8 * i + 4);
        files[i].folder = 0xffff;
    }
    for (u32 d = 0; d < nfolders; ++d) {
        u32 at = le32(fnt + 8 * d), id = le16(fnt + 8 * d + 4);
        while (at < fnt_size && fnt[at] != 0) {
            const u32 n = fnt[at] & 0x7f;
            if (fnt[at] & 0x80) {
                const u32 child = le16(fnt + at + 1 + n) & 0xfffu;
                if (child < nfolders) folders[child] = (Folder){(u16)d, at};
                at += n + 3;
            } else {
                if (id < nfiles) {
                    files[id].folder = (u16)d;
                    files[id].name = (u16)(at - le32(fnt + 8 * d)); /* im Verzeichnis: passt in 16 Bit */
                }
                ++id;
                at += n + 1;
            }
        }
    }
    free(fat);
    return 1;
}

static int path_of(u32 id, char *path, int size)
{
    char text[256];
    u32 at = sizeof(text) - 1, name, d = files[id].folder;
    if (d == 0xffff) {
        return 0;
    }
    text[at] = 0;
    name = le32(fnt + 8 * d) + files[id].name;
    for (;;) {
        const u32 n = fnt[name] & 0x7f;
        if (n + 1 > at) return 0;
        at -= n;
        memcpy(text + at, fnt + name + 1, n);
        if (d == 0) break;
        text[--at] = '/';
        name = folders[d].name;
        d = folders[d].parent;
    }
    if ((int)(sizeof(text) - at) > size) {
        return 0;
    }
    memcpy(path, text + at, sizeof(text) - at);
    return 1;
}

int khdays_rom_file_count(void) { return read_names() ? (int)nfiles : 0; }
int khdays_rom_file_info(int id, char *path, int size, u32 *offset, u32 *bytes)
{
    read_names();
    if (id < 0 || (u32)id >= nfiles || !path_of((u32)id, path, size)) {
        return 0;
    }
    *offset = files[id].top;
    *bytes = files[id].bottom - files[id].top;
    return 1;
}
int khdays_rom_file_at(u32 offset, char *path, int size, u32 *within)
{
    read_names();
    for (u32 i = 0; i < nfiles; ++i) {
        if (offset >= files[i].top && offset < files[i].bottom && path_of(i, path, size)) {
            *within = offset - files[i].top;
            return 1;
        }
    }
    return 0;
}
int khdays_rom_find(const char *path, u32 *offset, u32 *size)
{
    char name[256];
    path += path[0] == '/';
    read_names();
    for (u32 i = 0; i < nfiles; ++i) {
        if (path_of(i, name, sizeof(name)) && strcmp(name, path) == 0) {
            *offset = files[i].top;
            *size = files[i].bottom - files[i].top;
            return 1;
        }
    }
    return 0;
}
KhdaysRomReader *khdays_rom_reader_new(void) { return (KhdaysRomReader *)header; } /* ein Thread, eine Datei */
void khdays_rom_reader_read(KhdaysRomReader *reader, u32 offset, u8 *destination, u32 size)
{
    (void)reader;
    raw_read(offset, destination, size);
}

const u8 *khdays_rom_header(void) { return header; }
int khdays_rom_is_us(void) { return us_card; }
int khdays_rom_language(int language) { return us_card && language != 1 && language != 2 ? 1 : language; } /* US: nur Englisch und Franzoesisch */
u32 khdays_rom_overlay_home(int id) { return id >= 0 && id <= KHDAYS_ENEMY_OVERLAY_LAST ? homes[id] : 0; }

void khdays_rom_read(u32 offset, u8 *destination, u32 size)
{
    raw_read(offset, destination, size);
    if (offset < table_at + table_size && table_at < offset + size) {
        const u32 from = offset > table_at ? offset : table_at;
        const u32 to = offset + size < table_at + table_size ? offset + size : table_at + table_size;
        memcpy(destination + (from - offset), table + (from - table_at), to - from);
    }
}

/* files.h: die Dateizugriffe des Spiels gehen ohne den Umweg ueber den Kartenbus hierher. */
int khdays_files_mode(void) { return 0; }
void khdays_files_read(u32 src, void *dst, u32 len) { khdays_rom_read(src, dst, len); }
u32 khdays_files_chip_id(void) { return 0u; /* wie KHDAYS_CARD_CHIP_ID in card.h */ }
void khdays_files_card_page(u32 address, u8 *page)
{
    khdays_rom_read(address < 0x8000 ? 0x8000 + (address & 0x1ff) : address, page, 0x200);
}
