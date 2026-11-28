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

# x86-64: hand-written LZO1X decoder (set NOASM=1 to disable)
ARCH   := $(shell $(CC) -dumpmachine)
ifeq ($(NOASM),)
ifneq ($(filter x86_64-%,$(ARCH)),)
override CFLAGS += -DPLZO_ASM_X64
OBJ    += $(BUILD)/plzo_1x_d_x64.o
endif
endif

$(BUILD)/plzo_1x_d_x64.o: asm/plzo_1x_d_x64.S | $(BUILD)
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
cli: $(BUILD)/plzo
$(BUILD)/plzo: src/plzo_cli.pas $(CLI_UNITS) | $(BUILD)
	mkdir -p $(BUILD)/fpc
	PLZO_COMMIT=$(PLZO_COMMIT) $(FPC) -O3 -FU$(BUILD)/fpc -Fupas -Fipas -o$(BUILD)/plzo src/plzo_cli.pas

# the command from the outside (tests/cli.sh); CLI_WORK: its work directory
CLI_WORK ?= $(BUILD)/cli-test
test-cli: $(BUILD)/plzo
	bash tests/cli.sh $(BUILD)/plzo $(CLI_WORK)

# the Windows build, cross-compiled (FPC's win64 units needed)
cli-win64: | $(BUILD)
	mkdir -p $(BUILD)/fpc-win64
	PLZO_COMMIT=$(PLZO_COMMIT) $(FPC) -Twin64 -O3 -FU$(BUILD)/fpc-win64 -Fupas -Fipas -o$(BUILD)/plzo.exe src/plzo_cli.pas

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
# the sanitizers with the C decoder, and as built (x86-64: the assembly one)
SAN := -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer
TEST7Z_FILES ?= README.md c/plzo_1x_999.c asm/plzo_1x_d_x64.S doc/PROVENANCE.md
test-7z: $(OBJ) $(BUILD)/plzo7z.o
	$(CC) -std=c99 $(SAN) -Ic tests/test_7z.c c/plzo7z.c $(LIBSRC) -o $(BUILD)/test_7z_san
	$(CC) $(CFLAGS) tests/test_7z.c $(OBJ) $(BUILD)/plzo7z.o -o $(BUILD)/test_7z
	$(BUILD)/test_7z_san -fuzz 2000 $(TEST7Z_FILES)
	$(BUILD)/test_7z -fuzz 2000 $(TEST7Z_FILES)

.PHONY: 7z 7z-win test-7z
