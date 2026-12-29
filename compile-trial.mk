# Etappe 1: Uebersetzt den Spielcode der Dekompilierung probeweise fuer den New 3DS.
# Es wird nichts gelinkt. Ziel ist nur die Liste der Dateien, die noch Handarbeit brauchen.

DECOMP := ../khdays-decomp
CC     := C:/devkitPro/devkitARM/bin/arm-none-eabi-gcc.exe
CXX    := C:/devkitPro/devkitARM/bin/arm-none-eabi-g++.exe

ARCH   := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft -marm
COMMON := $(ARCH) -c -O2 -w -fpermissive -fsigned-char -fno-short-enums \
          -fno-strict-aliasing -mword-relocations -I$(DECOMP)/include
CFLAGS   := $(COMMON) -std=gnu99 -fno-toplevel-reorder -fno-zero-initialized-in-bss
CXXFLAGS := $(COMMON) -fno-exceptions -fno-rtti

# Dateien in excluded.txt brauchen eigenen Ersatz fuer den 3DS.
EXCLUDED := $(shell grep -v '^\#' excluded.txt)
SRCS := $(filter-out $(EXCLUDED),$(shell cd $(DECOMP) && find src libs -name '*.c' -o -name '*.cpp'))
OBJS := $(addprefix obj/,$(addsuffix .o,$(SRCS)))
$(shell mkdir -p $(sort $(dir $(OBJS))))

all: $(OBJS)

obj/%.c.o: $(DECOMP)/%.c
	@$(CC) $(CFLAGS) $< -o $@

obj/%.cpp.o: $(DECOMP)/%.cpp
	@$(CXX) $(CXXFLAGS) $< -o $@
