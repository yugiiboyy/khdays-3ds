/* Wird vor jede Datei des Spielcodes gesetzt (devkitARM). Gegenstueck zu khdays-port/port/compat/decomp_compat.h
 * (MIT): dieselben Makros, aber fuer GCC und echte 32-Bit-Zeiger. */
#ifndef KH_DECOMP_COMPAT_H
#define KH_DECOMP_COMPAT_H

/* Der DS-Speicher liegt auf dem 3DS um diesen Betrag verschoben im Heap-Bereich (tools/prepare3ds.py). */
#define KH_DS_DELTA 0x08000000u
#define KH_DS(address) ((address) + KH_DS_DELTA)

#define __cdecl

static inline unsigned int khdays_clz(unsigned int x)
{
    __asm__("clz %0, %1" : "=r"(x) : "r"(x));
    return x;
}

/* Startwerte der Spieldaten: Die Laufzeit kopiert sie beim Laden des Moduls an ihren Platz
 * (-1 Hauptmodul, -2 ITCM, -3 DTCM, sonst die Nummer des Overlays). */
struct khdays_data_init {
    void *address;
    const void *init;
    unsigned int size;
    int module;
};
#define KHDAYS_DATA_INIT(name, module)                                                                                 \
    __attribute__((section("khdi"), used)) const struct khdays_data_init khdays_init_##name = {                        \
        (void *)&name, (const void *)&name##__khdays_init, sizeof(name##__khdays_init), module};

__attribute__((noreturn)) void khdays_abi_gap(const char *what);
#define KHDAYS_ABI_GAP(what) (khdays_abi_gap(what), 0)

/* DS-Register: einfache Register sind Speicher, die uebrigen laufen ueber die Laufzeit. */
void *khdays_io_cp(unsigned int offset, int size);
#define khdays_io_plain(offset) ((void *)(KH_DS(0x04000000u) + (offset)))
#define KHDAYS_IO_ADDRESS(pointer) ((unsigned int)(pointer))
unsigned int khdays_io_load(unsigned int address, int size);
void khdays_io_store(unsigned int address, int size, unsigned int value);

#define KHDAYS_ARRAY_ASSIGN(T, n, dst, src) __builtin_memmove((dst), (src), sizeof(T) * (n))

#endif
