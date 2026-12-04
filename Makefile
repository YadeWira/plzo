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
# pc's lz6 (vendor/lz6, C, MIT): its objects go in too (PLZO_LZ6; NOLZ6=1: not,
# and pc says so)
LZ6DIR  := vendor/lz6/lib
LZ6SRC  := $(LZ6DIR)/lz6.c $(LZ6DIR)/lz6hc.c $(LZ6DIR)/lz6frame.c $(LZ6DIR)/xxhash.c \
           $(LZ6DIR)/entropy/lz6seq.c $(LZ6DIR)/entropy/lz6fse.c $(LZ6DIR)/entropy/lz6huf.c
LZ6OBJ  := $(if $(NOLZ6),,$(patsubst %.c,$(BUILD)/lz6/%.o,$(notdir $(LZ6SRC))))
LZ6GLUE := vendor/lz6-glue/plzo_lz6_glue.h
LZ6FLAGS := -O2 -DXXH_NAMESPACE=LZ6_ -include $(LZ6GLUE) -I$(LZ6DIR) -I$(LZ6DIR)/entropy
# macOS: the BMI2 dispatch's __builtin_cpu_supports needs compiler-rt, which FPC does not link
ifeq ($(UNAME),Darwin)
LZ6CFLAGS += -DLZ6SEQ_NO_DYNAMIC_BMI2
endif
$(BUILD)/lz6/%.o: $(LZ6DIR)/%.c $(wildcard $(LZ6DIR)/*.h $(LZ6DIR)/entropy/*.h) $(LZ6GLUE)
	mkdir -p $(BUILD)/lz6
	$(CC) $(LZ6FLAGS) $(LZ6CFLAGS) -c $< -o $@
$(BUILD)/lz6/%.o: $(LZ6DIR)/entropy/%.c $(wildcard $(LZ6DIR)/*.h $(LZ6DIR)/entropy/*.h) $(LZ6GLUE)
	mkdir -p $(BUILD)/lz6
	$(CC) $(LZ6FLAGS) $(LZ6CFLAGS) -c $< -o $@
CLI_LZ6 := $(if $(LZ6OBJ),-dPLZO_LZ6 -Fo$(BUILD)/lz6)
# units built with and without lz6 differ (PLZO_LZ6): each set has its own
# directory, so that switching NOLZ6 never links a stale one
FPCOUT  := $(BUILD)/fpc$(if $(LZ6OBJ),,-nolz6)
cli: $(BUILD)/plzo
# the flags of the last build: a change (NOLZ6, NOASM) relinks the command
CLI_FLAGS := $(CLI_ASM) $(CLI_LZ6)
$(BUILD)/cli-flags: FORCE | $(BUILD)
	@echo '$(CLI_FLAGS)' | cmp -s - $@ || echo '$(CLI_FLAGS)' > $@
$(BUILD)/plzo: src/plzo_cli.pas $(CLI_UNITS) $(ASMOBJ) $(LZ6OBJ) $(BUILD)/cli-flags | $(BUILD)
	mkdir -p $(FPCOUT)
	PLZO_COMMIT=$(PLZO_COMMIT) $(FPC) -O3 -FU$(FPCOUT) -Fupas -Fipas $(CLI_ASM) $(CLI_LZ6) -o$(BUILD)/plzo src/plzo_cli.pas

# the command from the outside (tests/cli.sh); CLI_WORK: its work directory
CLI_WORK ?= $(BUILD)/cli-test
test-cli: $(BUILD)/plzo
	bash tests/cli.sh $(BUILD)/plzo $(CLI_WORK)

# the Windows build, cross-compiled (FPC's win64 units needed), with the
# x86-64 assembly decoder and lz6 (pc) when MINGW64 (their compiler) is there.
# The .exe is linked inside fpc-win64: FPC also looks for objects beside the
# program it writes, and build/ holds this machine's (ELF) one
MINGW64 ?= x86_64-w64-mingw32-gcc
cli-win64: | $(BUILD)
	mkdir -p $(BUILD)/fpc-win64
	if [ -z "$(NOASM)" ] && command -v $(MINGW64) >/dev/null; then \
	  $(MINGW64) -c asm/plzo_1x_d_x64.S -o $(BUILD)/fpc-win64/plzo_1x_d_x64.o && asm="-dPLZO_ASM -Fo$(BUILD)/fpc-win64"; fi; \
	lz6=""; if [ -z "$(NOLZ6)" ] && command -v $(MINGW64) >/dev/null; then \
	  mkdir -p $(BUILD)/fpc-win64/lz6 && for f in $(LZ6SRC); do \
	    $(MINGW64) $(LZ6FLAGS) -DLZ6SEQ_NO_DYNAMIC_BMI2 -c $$f -o $(BUILD)/fpc-win64/lz6/$$(basename $$f .c).o || exit 1; \
	  done && lz6="-dPLZO_LZ6 -Fo$(BUILD)/fpc-win64/lz6"; fi; \
	PLZO_COMMIT=$(PLZO_COMMIT) $(FPC) -Twin64 -O3 -FU$(BUILD)/fpc-win64 -Fupas -Fipas $$asm $$lz6 -o$(BUILD)/fpc-win64/plzo.exe src/plzo_cli.pas
	cp $(BUILD)/fpc-win64/plzo.exe $(BUILD)/plzo.exe

.PHONY: cli test-cli cli-win64 FORCE
FORCE:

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
