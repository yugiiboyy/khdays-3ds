# Uebersetzt den vorbereiteten Spielcode (tools/prepare3ds.py) fuer den New 3DS.
include build/gen/sources.mk

PORT := ../khdays-port
CC   := C:/devkitPro/devkitARM/bin/arm-none-eabi-gcc.exe

# GCC braucht einen beschreibbaren Ordner fuer Zwischendateien
TMPD := $(shell cygpath -m "$(CURDIR)")/build/tmp
export TMP := $(TMPD)
export TEMP := $(TMPD)
export TMPDIR := $(TMPD)

ARCH   := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft -marm
CFLAGS := $(ARCH) -c -O2 -w -fpermissive -std=gnu99 -fsigned-char -fno-short-enums -fpack-struct=4 \
          -fno-strict-aliasing -fwrapv -fno-builtin -mword-relocations \
          -include compat/decomp_compat.h -Dmain=khdays_NitroMain -DCreateThread=khdays_game_CreateThread \
          -Ibuild/gen/include/port -Ibuild/gen/include/decomp

OBJS := $(patsubst %,build/game/%.o,$(GAME))
$(shell mkdir -p $(sort $(dir $(OBJS))))

all: $(OBJS)

build/game/%.o: build/gen/src/%
	@$(CC) $(CFLAGS) $< -o $@
