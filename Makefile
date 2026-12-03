# plzo - build the C library (static, shared, and a liblzo2-compatible shared object)
CC      ?= cc
CFLAGS  ?= -O2
override CFLAGS += -std=c99 -Wall -Wextra -fPIC -Ic
BUILD   := build
.DEFAULT_GOAL := all

LIBSRC := c/plzo_1x_d.c c/plzo_1bcf_d.c c/plzo_1b_d.c c/plzo_1c_d.c c/plzo_1f_d.c \
          c/plzo_1_d.c c/plzo_2a_d.c \
          c/plzo_1x_c1.c c/plzo_1x_999.c c/plzo_1c_999.c c/plzo_2a_999.c c/plzo_1bc_c.c c/plzo_1_c.c c/plzo_1f_c.c c/plzo_1x_opt.c c/plzo_lzop.c c/plzo_sa.c \
          c/plzo_check.c c/lzo_api.c
LIBSRC := $(filter-out c/plzo_1bcf_d.c,$(LIBSRC))
OBJ    := $(LIBSRC:c/%.c=$(BUILD)/%.o)

# x86-64 and AArch64: a hand-written LZO1X decoder (asm/; NOASM=1: the C one
# alone). ASMOBJ is also what the Pascal command links (make cli).
ARCH   := $(shell $(CC) -dumpmachine)
ASMOBJ :=
ifeq ($(NOASM),)
ifneq ($(filter x86_64-%,$(ARCH)),)
override CFLAGS += -DPLZO_ASM_X64
ASMOBJ := $(BUILD)/plzo_1x_d_x64.o
endif
ifneq ($(filter aarch64-% arm64-%,$(ARCH)),)
override CFLAGS += -DPLZO_ASM_A64
ASMOBJ := $(BUILD)/plzo_1x_d_a64.o
endif
endif
OBJ    += $(ASMOBJ)

$(BUILD)/plzo_1x_d_x64.o: asm/plzo_1x_d_x64.S | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@
$(BUILD)/plzo_1x_d_a64.o: asm/plzo_1x_d_a64.S | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

all: $(BUILD)/libplzo.a $(BUILD)/libplzo.so $(BUILD)/liblzo2.so.2

$(BUILD)/%.o: c/%.c c/plzo_int.h $(wildcard c/*.inc) | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/libplzo.a: $(OBJ)
	ar rcs $@ $^

UNAME := $(shell uname -s)
ifeq ($(UNAME),Darwin)
SONAME = -Wl,-install_name,@rpath/$(1)
else
SONAME = -Wl,-soname,$(1)
endif

$(BUILD)/libplzo.so: $(OBJ)
	$(CC) $(CFLAGS) $(LDFLAGS) -shared $(call SONAME,libplzo.so.0) -o $@ $^

# drop-in replacement for the system LZO library (same symbols, same soname)
$(BUILD)/liblzo2.so.2: $(OBJ)
	$(CC) $(CFLAGS) $(LDFLAGS) -shared $(call SONAME,liblzo2.so.2) -o $@ $^

clean:
	rm -rf $(BUILD)

.PHONY: all clean

# command-line tool (FreePascal)
FPC ?= fpc
# the commit goes into plzo --version (PLZO_COMMIT, from git when not set)
PLZO_COMMIT ?= $(shell git rev-parse --short HEAD 2>/dev/null)
CLI_UNITS := $(wildcard pas/*.pas pas/*.inc)
# the assembly LZO1X decoder of this machine goes in too (PLZO_ASM; NOASM=1: not)
CLI_ASM := $(if $(ASMOBJ),-dPLZO_ASM -Fo$(BUILD))
cli: $(BUILD)/plzo
$(BUILD)/plzo: src/plzo_cli.pas $(CLI_UNITS) $(ASMOBJ) | $(BUILD)
	mkdir -p $(BUILD)/fpc
	PLZO_COMMIT=$(PLZO_COMMIT) $(FPC) -O3 -FU$(BUILD)/fpc -Fupas -Fipas $(CLI_ASM) -o$(BUILD)/plzo src/plzo_cli.pas

# the command from the outside (tests/cli.sh); CLI_WORK: its work directory
CLI_WORK ?= $(BUILD)/cli-test
test-cli: $(BUILD)/plzo
	bash tests/cli.sh $(BUILD)/plzo $(CLI_WORK)

# the Windows build, cross-compiled (FPC's win64 units needed), with the
# x86-64 assembly decoder when MINGW64 (the assembler for its object) is there.
# The .exe is linked inside fpc-win64: FPC also looks for objects beside the
# program it writes, and build/ holds this machine's (ELF) one
MINGW64 ?= x86_64-w64-mingw32-gcc
cli-win64: | $(BUILD)
	mkdir -p $(BUILD)/fpc-win64
	if [ -z "$(NOASM)" ] && command -v $(MINGW64) >/dev/null; then \
	  $(MINGW64) -c asm/plzo_1x_d_x64.S -o $(BUILD)/fpc-win64/plzo_1x_d_x64.o && asm="-dPLZO_ASM -Fo$(BUILD)/fpc-win64"; fi; \
	PLZO_COMMIT=$(PLZO_COMMIT) $(FPC) -Twin64 -O3 -FU$(BUILD)/fpc-win64 -Fupas -Fipas $$asm -o$(BUILD)/fpc-win64/plzo.exe src/plzo_cli.pas
	cp $(BUILD)/fpc-win64/plzo.exe $(BUILD)/plzo.exe

.PHONY: cli test-cli cli-win64

# 7-Zip codec plugin (c/plzo7z.c): the whole library plus 7-Zip's exports,
# for the Codecs folder next to 7-Zip. Windows builds: make 7z-win
ifneq ($(findstring mingw,$(ARCH)),)
PLUG7Z      := $(BUILD)/plzo7z.dll
PLUG7Z_LIBS := -static-libgcc -loleaut32 -Wl,--kill-at -Wl,--export-all-symbols
else
PLUG7Z      := $(BUILD)/plzo7z.so
PLUG7Z_LIBS :=
endif
7z: $(PLUG7Z)
$(PLUG7Z): $(OBJ) $(BUILD)/plzo7z.o
	$(CC) $(CFLAGS) $(LDFLAGS) -shared -o $@ $^ $(PLUG7Z_LIBS)
7z-win:
	$(MAKE) 7z BUILD=build/win64 CC=x86_64-w64-mingw32-gcc
	$(MAKE) 7z BUILD=build/win32 CC=i686-w64-mingw32-gcc


# the plugin driven as 7-Zip drives it: round trips and damaged streams, under
# the sanitizers with the C decoder, and as built (x86-64 and AArch64: the
# assembly one)
SAN := -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer
TEST7Z_FILES ?= README.md c/plzo_1x_999.c asm/plzo_1x_d_x64.S doc/PROVENANCE.md
test-7z: $(OBJ) $(BUILD)/plzo7z.o
	$(CC) -std=c99 $(SAN) -Ic tests/test_7z.c c/plzo7z.c $(LIBSRC) -o $(BUILD)/test_7z_san
	$(CC) $(CFLAGS) tests/test_7z.c $(OBJ) $(BUILD)/plzo7z.o -o $(BUILD)/test_7z
	$(BUILD)/test_7z_san -fuzz 2000 $(TEST7Z_FILES)
	$(BUILD)/test_7z -fuzz 2000 $(TEST7Z_FILES)

.PHONY: 7z 7z-win test-7z

# the assembly LZO1X decoder against the C one (tests/asm_diff.c): LZO1X-1 and
# LZO1X-999 streams of ASM_FILES, then ASM_FUZZ random inputs; every stream
# whole, cut short and damaged, with exact, short and random output room
ASM_FILES ?= README.md c/plzo_1x_999.c doc/PROVENANCE.md asm/plzo_1x_d_x64.S
ASM_FUZZ  ?= 30000
test-asm: $(ASMOBJ)
	@if [ -z "$(ASMOBJ)" ]; then echo "test-asm: no assembly decoder in this build"; else \
	  $(CC) $(CFLAGS) tests/asm_diff.c c/plzo_1x_d.c c/plzo_1x_c1.c c/plzo_1x_999.c $(ASMOBJ) -o $(BUILD)/asm_diff && \
	  $(BUILD)/asm_diff -n $(ASM_FUZZ) $(ASM_FILES); fi

.PHONY: test-asm
