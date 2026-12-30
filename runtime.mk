# Laufzeit und uebernommene Teile. Aufruf: make -f runtime.mk
include build/port.mk
DKA  := C:/devkitPro/devkitARM
CTRU := C:/devkitPro/libctru
CC   := $(DKA)/bin/arm-none-eabi-gcc.exe
TMPD := $(shell cygpath -m "$(CURDIR)")/build/tmp
export TMP := $(TMPD)
export TEMP := $(TMPD)
export TMPDIR := $(TMPD)
ARCH   := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft -mword-relocations
CFLAGS := $(ARCH) -D__3DS__ -O2 -std=gnu11 -fno-strict-aliasing -fwrapv -include compat/hal_compat.h -Icompat/win -Ibuild -Ibuild/port -I$(CTRU)/include $(EXTRA)

CXXFLAGS := $(ARCH) -D__3DS__ -O2 -std=gnu++20 -fno-math-errno -fno-trapping-math -fno-strict-aliasing -fwrapv -w -include compat/mods_compat.hpp -Icompat/win -Ibuild -Ibuild/port -I../khdays-port/assets/include -I$(CTRU)/include $(EXTRA)
ASSETS := kh2_bar kh2_map kh2_mdlx kh2_motion mesh animation filesystem dds message

OWN  := $(patsubst source/%,build/rt/%.o,$(wildcard source/*.c source/*.cpp source/*.s)) $(ASSETS:%=build/rt/assets/%.o)
PORTO := $(patsubst %,build/rt/port/%.o,$(PORTSRC))
MOBI := ../khdays-port/external/khdays-decomp/libs/mobiclip/video/portable
GEN  := build/rt/ovcalls.o build/rt/ds_functions.o build/rt/mobiclip.o build/rt/mobiclip_ref.o build/rt/kh_shbin.o
$(shell mkdir -p build/rt build/rt/assets $(sort $(dir $(PORTO))))

all: $(OWN) $(PORTO) $(GEN)

build/kh_shbin.h: build/kh.shbin
	@cd build && C:/devkitPro/tools/bin/bin2s.exe -H kh_shbin.h kh.shbin > kh_shbin.s
build/kh.shbin: source/kh.v.pica
	@C:/devkitPro/tools/bin/picasso.exe -o $@ $<
build/rt/kh_shbin.o: build/kh_shbin.h
	@$(CC) $(ARCH) -c build/kh_shbin.s -o $@
build/rt/hud.c.o build/rt/fast2d.c.o build/rt/gpu.c.o build/rt/display.c.o: source/hud.h source/gpu.h
build/rt/gpu.c.o: build/kh_shbin.h source/gpu.h source/fast2d.h source/mods.h
build/rt/mods.c.o build/rt/main.c.o: source/mods.h
build/rt/skin.c.o build/rt/mods.c.o build/rt/gpu.c.o build/rt/port/gfx/g3d_geometry.c.o: source/skin.h
build/rt/skin.c.o: source/gpu.h
build/rt/skin.c.o: CFLAGS += -O3 -ffast-math
$(filter build/rt/port/runtime/mods/%,$(PORTO)): source/skin.h source/read_whole.h $(wildcard build/port/runtime/mods/*.h build/port/runtime/mods/secondary/*.h) build/port/gfx/g3d.h
build/rt/gpu.c.o build/rt/display.c.o build/rt/port/gfx/g3d_geometry.c.o: build/port/gfx/g3d.h
build/rt/scenes.c.o: build/scenes.inc
build/rt/display.c.o: source/gpu.h source/fast2d.h
build/rt/fast2d.c.o: source/fast2d.h
build/rt/fast2d.c.o: CFLAGS += -O3

build/rt/%.c.o: source/%.c source/kh3ds.h source/window.h
	@$(CC) $(CFLAGS) -Wall -c $< -o $@
build/rt/%.cpp.o: source/%.cpp $(wildcard build/port/runtime/mods/*.h)
	@$(CC) $(CXXFLAGS) -c $< -o $@
build/rt/assets/%.o: ../khdays-port/assets/src/%.cpp
	@$(CC) $(CXXFLAGS) -c $< -o $@
build/rt/assets/kh2_mdlx.o: build/port/assets/kh2_mdlx.cpp source/read_whole.h
	@$(CC) $(CXXFLAGS) -c $< -o $@
build/rt/assets/kh2_motion.o: build/port/assets/kh2_motion.cpp
	@$(CC) $(CXXFLAGS) -O3 -c $< -o $@
build/rt/port/runtime/mods/models.cpp.o: CXXFLAGS += -O3
build/rt/port/%.cpp.o: build/port/%.cpp
	@$(CC) $(CXXFLAGS) -c $< -o $@
build/rt/%.s.o: source/%.s
	@$(CC) $(ARCH) -mfpu=vfpv2 -c $< -o $@
build/rt/port/%.o: build/port/%
	@$(CC) $(CFLAGS) -fno-short-enums -Dexit=kh_port_exit -w -fpermissive -c $< -o $@
build/rt/ovcalls.o: build/gen/ovcalls.s
	@$(CC) $(ARCH) -c $< -o $@
build/rt/ds_functions.o: build/gen/stage1/ds_functions.c
	@$(CC) $(ARCH) -O2 -w $(foreach n,strcmp strcpy strlen strncmp strncpy strtol toupper abs,-Dkhdays_msl_$(n)=$(n)) -fno-builtin -c $< -o $@
build/rt/mobiclip.o: $(MOBI)/mobiclip_frame_core.cpp
	@$(CC) $(ARCH) -O2 -w -fno-exceptions -fno-rtti -c $< -o $@
build/rt/mobiclip_ref.o: $(MOBI)/mobiclip_reference.cpp
	@$(CC) $(ARCH) -O2 -w -fno-exceptions -fno-rtti -c $< -o $@
