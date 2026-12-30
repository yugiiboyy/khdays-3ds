/* Was Firmware und Startcode des DS vor main tun, nach runtime/core/start.c aus khdays-port (MIT). */
#include <string.h>
#include "../build/port/hal/hal.h"
#include "../build/port/host/app/context.h"
#include "../build/port/runtime/core/io.h"
#include "../build/port/runtime/core/rom.h"
#include "../build/port/runtime/core/runtime.h"
#include "../build/port/runtime/core/events.h"
#include "../build/port/runtime/core/threads.h"
#include "../build/port/runtime/core/window.h"
#include "kh3ds.h"

extern void khdays_NitroMain(void);
extern void _fp_init(void);
extern void NitroStartUp(void);
extern void __call_static_initializers(void);
extern void AutoloadCallback(void);
extern void MIi_UncompressBackward(void *bottom);
extern void func_01ff8148(void); /* OS_IrqHandler */
extern void kh_translate_list(u32 *list, u32 count);
extern u32 ARM9_CTOR_START[];

#define PARAMS ((volatile u32 *)KHDAYS_W(0x02000b68))

static void clear32(u32 value, u32 address, u32 size)
{
    volatile u32 *d = KHDAYS_W(address);
    for (u32 i = 0; i < size / 4; ++i) {
        d[i] = value;
    }
}

static void load_static_module(void)
{
    const u32 *h = (const u32 *)khdays_rom_header();
    khdays_rom_read(h[8], KHDAYS_W(h[10]), h[11]);
}

static void autoload(void)
{
    const volatile u32 *info = KHDAYS_W(PARAMS[0]);
    const volatile u32 *const end = KHDAYS_W(PARAMS[1]);
    const u8 *source = KHDAYS_W(PARAMS[2]);
    for (; info != end; info += 3) {
        u8 *d = KHDAYS_W(info[0]);
        memmove(d, source, info[1]);
        memset(d + info[1], 0, info[2]);
        source += info[1];
    }
    AutoloadCallback();
}

/* US-Fassung: das Abbild an die Adressen der EU-Fassung schieben, nach autoload und dem Loeschen des BSS (die gehen nach
 * den Angaben des Moduls selbst); nach move_us_image in runtime/core/start.c aus khdays-port (MIT). */
static void move_us_image(void)
{
    static const u32 tables[2] = {0x01ffa1f8, 0x01ffa598}; /* NNSi_G3dSendTexMtxMode0/2 */
    const u32 end = PARAMS[3];
    if (!khdays_rom_is_us()) return;
    memmove(KHDAYS_W(KHDAYS_US_SHIFT_FROM + KHDAYS_US_SHIFT), KHDAYS_W(KHDAYS_US_SHIFT_FROM), end - KHDAYS_US_SHIFT_FROM);
    for (int t = 0; t < 2; ++t) {
        u32 *f = KHDAYS_W(tables[t]);
        for (int i = 0; i < 8; ++i) {
            if (f[i] >= KHDAYS_US_SHIFT_FROM && f[i] < end) f[i] += KHDAYS_US_SHIFT;
        }
    }
    kh_log("Start: US-Modul verschoben");
}

void kh_run_game(void *reset)
{
    (void)reset;
    load_static_module();
    kh_log("Start: Hauptmodul geladen");
    IO32(0x208) = 0x04000000;
    clear32(0, 0x027e0000, 0x4000);
    clear32(0, 0x05000000, 0x400);
    clear32(0x0200, 0x07000000, 0x400);
    if (PARAMS[5] != 0) {
        MIi_UncompressBackward(KHDAYS_W(PARAMS[5]));
    }
    autoload();
    clear32(0, PARAMS[3], PARAMS[4] - PARAMS[3]);
    move_us_image();
    khdays_data_init(-1);
    khdays_data_init(-2);
    khdays_data_init(-3);
    kh_translate_list(ARM9_CTOR_START, 0);
    kh_translate_list(KHDAYS_W(0x01ffa1f8), 8); /* NNSi_G3dSendTexMtxMode0/2 */
    kh_translate_list(KHDAYS_W(0x01ffa598), 8);
    *(volatile u32 *)KHDAYS_W(0x027fff9c) = 0;
    *(volatile u32 *)KHDAYS_W(0x027e3ffc) = (u32)func_01ff8148;
    kh_log("Start: Spieldaten eingesetzt");
    _fp_init();
    NitroStartUp();
    __call_static_initializers();
    kh_log("Start: main des Spiels");
    khdays_NitroMain();
    kh_fatal("main des Spiels ist zurueckgekehrt");
}

static u32 reset_parameter;

static void reset_boot(void *unused)
{
    (void)unused;
    khdays_threads_reset();
    memset(KHDAYS_W(0x02000000), 0, 0x400000);
    memset(KHDAYS_W(0x03000000), 0, 0x8000);
    kh_overlays_reset();
    khdays_events_reset();
    kh_sound_reset();
    khdays_boot_reset_parameter(reset_parameter);
    khdays_boot_environment();
    khdays_io_reset();
    kh_run_game((void *)1);
}

void khdays_reset_system(u32 parameter)
{
    kh_log("Neustart des Spiels (Parameter %08x)", parameter);
    reset_parameter = parameter;
    khdays_context_switch(khdays_context_create(reset_boot, NULL));
}
