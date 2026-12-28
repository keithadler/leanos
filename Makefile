# leanos: a kernel whose decisions are written and proved in Lean 4, for the Raspberry Pi 4.
#
#   make          build build/leanos.elf (and check every proof), and print how much of its
#                 64 KiB code run each user program takes (tools/codesize.py)
#   make run      boot it in QEMU, headless (serial on the terminal; watch the screen in
#                 the browser console, tools/serve.py)
#   make test     boot it, start the apps, and check the transcripts and the screens (JOBS=N at once)
#   make proofs   check the proofs only
#   make mutants  break the kernel on purpose and check the proofs notice
#   make stackcheck  the kernel stack's worst case, computed from the code (make test runs it)
#   make pi-image    build/leanos-pi4.img, the card a Raspberry Pi 4 boots
#   make pi-bringup  build/leanos-pi4-bringup.img: the same, with the first-boot diagnostics
#                    (LED blink codes for every boot step, step times, more of the board)
#   make pi-selftest build/leanos-pi4-selftest.img: the bring-up card, and selftest, which
#                    checks the board at boot and reports on serial and on the screen

TOOLCHAIN := $(shell cat lean-toolchain | sed 's|/|--|; s|:|---|')
LEAN_HOME := $(HOME)/.elan/toolchains/$(TOOLCHAIN)
LEAN      := $(LEAN_HOME)/bin/lean
# The first make on a computer: have elan install the Lean the project pins before anything
# else, since the C below needs its headers and make -j would not wait for them.
ifeq ($(wildcard $(LEAN)),)
  $(info installing $(TOOLCHAIN), once)
  $(info $(shell lake --version 2>&1))
endif
# LLVM's bin folder: Homebrew's on macOS, else the system's (override: make LLVM=/path/to/llvm/bin)
LLVM      ?= $(firstword $(wildcard /opt/homebrew/opt/llvm/bin /usr/local/opt/llvm/bin) $(lastword $(sort $(wildcard /usr/lib/llvm-*/bin))) /usr/bin)
CC        := $(LLVM)/clang
LD        := $(firstword $(wildcard $(LLVM)/ld.lld) ld.lld)
OBJCOPY   := $(LLVM)/llvm-objcopy
QEMU      := qemu-system-aarch64

TARGET  := --target=aarch64-none-elf
CFLAGS  := $(TARGET) -ffreestanding -fno-stack-protector -mstrict-align -O2 -g \
           -DNDEBUG -DLEANOS_QEMU -Irt/include -I$(LEAN_HOME)/include -ffunction-sections -fdata-sections
UCFLAGS := $(TARGET) -ffreestanding -fno-stack-protector -mgeneral-regs-only -O2 -fno-pic \
           -Wall -Werror
# Lean's generated C trips warnings that are not ours to fix.
LEANC_FLAGS := $(CFLAGS) -w

# The pieces of Lean's standard library the kernel imports (Init.Core and what it imports, and
# Init.Data.Array.Set, which writes one element of an array).
INIT_MODULES := Prelude Coe Notation SizeOf Tactics Core Data/Array/Set
INIT_C := $(patsubst %,build/c/Init_%.c,$(INIT_MODULES))
INIT_O := $(INIT_C:.c=.o)

KERNEL_LEAN_C := .lake/build/ir/LeanOS/Kernel.c
USER_PROGS := proc display mallory carol input settings security fs files launcher usb
USER_BINS := $(patsubst %,build/user/%.bin,$(USER_PROGS))

ARCH_O := build/boot.o build/kmain.o build/bootcon.o build/sd.o build/sha256.o build/pcie.o build/xhci.o build/genet.o build/rng.o build/runtime.o build/libc.o build/Kernel.o build/Manifest.o

.PHONY: all run test mutants proofs clean pi-image pi-bringup pi-selftest stackcheck
ASSET_BLOBS := $(patsubst %,build/assets/%.bin,display settings security files launcher open)

all: $(ASSET_BLOBS) build/kernel8.img build/sd-template.img build/sd-desktop.img build/codesize.txt proofs

# The asset blobs are real outputs, not intermediates: a missing one must be rebuilt.
.PRECIOUS: build/assets/%.bin

# Lake writes shared .olean files. Order its invocations even under make -j:
# FileAccess (needed by fs), then Manifest, Kernel and finally the proofs.
proofs: $(KERNEL_LEAN_C)
	lake build

# The boot manifest: what each task must be loaded with (code, then assets), hashed ("": no
# program: the open slots).
MANIFEST_INPUTS := build/user/proc.bin build/user/display.bin+build/assets/display.bin \
  build/user/mallory.bin build/user/carol.bin build/user/input.bin \
  "" build/user/settings.bin+build/assets/settings.bin \
  build/user/security.bin+build/assets/security.bin build/user/fs.bin \
  build/user/files.bin+build/assets/files.bin \
  "" "" "" "" "" "" build/user/launcher.bin+build/assets/launcher.bin build/user/usb.bin
# Always rerun: every target here is secondary (.SECONDARY, below), and with a programs'
# binaries missing (a fresh tree) make would take the manifest in git as up to date, even
# when a program's source changed, and link a kernel that refuses that program at boot.
# mkmanifest.py rewrites the file only when a hash changed, so nothing after it rebuilds
# for nothing.
LeanOS/Manifest.lean: tools/mkmanifest.py $(USER_BINS) $(ASSET_BLOBS) FORCE
	python3 tools/mkmanifest.py $@ $(MANIFEST_INPUTS)
.PHONY: FORCE
FORCE:

MANIFEST_LEAN_C := .lake/build/ir/LeanOS/Manifest.c
$(KERNEL_LEAN_C): LeanOS/Kernel.lean LeanOS/Manifest.lean $(MANIFEST_LEAN_C)
	lake build LeanOS.Kernel:c

$(MANIFEST_LEAN_C): LeanOS/Manifest.lean
	lake build LeanOS.Manifest:c

build/Manifest.o: $(MANIFEST_LEAN_C)
	@mkdir -p build
	$(CC) $(LEANC_FLAGS) -c $< -o $@

build/c/Init_%.c: $(LEAN_HOME)/src/lean/Init/%.lean
	@mkdir -p $(dir $@)
	$(LEAN) --root=$(LEAN_HOME)/src/lean -c $@ $<

build/c/Init_%.o: build/c/Init_%.c
	$(CC) $(LEANC_FLAGS) -c $< -o $@

build/Kernel.o: $(KERNEL_LEAN_C)
	@mkdir -p build
	$(CC) $(LEANC_FLAGS) -c $< -o $@

build/%.o: arch/%.c arch/arch.h arch/bootcon.h arch/xhci.h arch/genet.h build/user/font.h
	@mkdir -p build
	$(CC) $(CFLAGS) -Ibuild/user -Wall -Werror -c $< -o $@

build/%.o: rt/%.c arch/arch.h
	@mkdir -p build
	$(CC) $(CFLAGS) -Wall -Wno-unused-parameter -c $< -o $@

# Fonts and icons, rasterized and scaled for each task that uses them.
FONTS := assets/fonts
DISPLAY_ASSETS := font:1:$(FONTS)/Inter-Regular.ttf:15 font:2:$(FONTS)/Inter-SemiBold.ttf:15 \
  font:3:$(FONTS)/Inter-Regular.ttf:12 font:4:$(FONTS)/Inter-Bold.ttf:48 font:5:$(FONTS)/Inter-Medium.ttf:17 \
  icon:10:assets/icons/files.png:52 icon:11:assets/icons/settings.png:52 \
  icon:12:assets/icons/security.png:52 icon:13:assets/icons/apps.png:52 \
  icon:14:assets/icons/editor.png:52 icon:15:assets/icons/clock.png:52 icon:16:assets/icons/calculator.png:52 \
  icon:17:assets/icons/web.png:52 icon:18:assets/icons/shell.png:52

# The display maps only the first 168 pages of its spare run as assets (BAND_OFF in
# user/display.c): its band and window table follow them.
build/assets/display.bin: tools/mkassets.py Makefile $(wildcard assets/*/*)
	@mkdir -p build/assets
	python3 tools/mkassets.py $@ $(DISPLAY_ASSETS)
	@[ $$(wc -c < $@) -le $$((168 * 4096)) ] || { echo "$@: more than the 168 pages the display maps (BAND_OFF)"; rm -f $@; exit 1; }

SETTINGS_ASSETS := font:1:$(FONTS)/Inter-Regular.ttf:14 font:2:$(FONTS)/Inter-SemiBold.ttf:16 \
  font:3:$(FONTS)/Inter-Regular.ttf:12
SECURITY_ASSETS := $(SETTINGS_ASSETS)
FILES_ASSETS := $(SETTINGS_ASSETS) font:4:$(FONTS)/JetBrainsMono-Regular.ttf:12
LAUNCHER_ASSETS := font:1:$(FONTS)/Inter-Regular.ttf:13 font:2:$(FONTS)/Inter-SemiBold.ttf:20 \
  font:3:$(FONTS)/Inter-Regular.ttf:12 font:4:$(FONTS)/Inter-SemiBold.ttf:12 \
  icon:10:assets/icons/files.png:48 icon:11:assets/icons/settings.png:48 icon:12:assets/icons/security.png:48
# The fonts every program from the SD card gets (user/ui.h names them): at most 40 pages, since
# a C program's heap goes on after them (FONT_PAGES in user/posix/leanos.c).
OPEN_ASSETS := font:1:$(FONTS)/Inter-Regular.ttf:15 font:2:$(FONTS)/Inter-SemiBold.ttf:15 \
  font:3:$(FONTS)/Inter-Regular.ttf:12 font:4:$(FONTS)/Inter-Bold.ttf:26 \
  font:5:$(FONTS)/Inter-Medium.ttf:17 font:6:$(FONTS)/JetBrainsMono-Regular.ttf:15 \
  font:7:$(FONTS)/Inter-Bold.ttf:40 font:8:$(FONTS)/Inter-SemiBold.ttf:12 \
  font:9:$(FONTS)/JetBrainsMono-Regular.ttf:12

build/assets/settings.bin: tools/mkassets.py Makefile $(wildcard assets/fonts/*)
	@mkdir -p build/assets
	python3 tools/mkassets.py $@ $(SETTINGS_ASSETS)

build/assets/security.bin: tools/mkassets.py Makefile $(wildcard assets/fonts/*)
	@mkdir -p build/assets
	python3 tools/mkassets.py $@ $(SECURITY_ASSETS)

build/assets/files.bin: tools/mkassets.py Makefile $(wildcard assets/fonts/*)
	@mkdir -p build/assets
	python3 tools/mkassets.py $@ $(FILES_ASSETS)

build/assets/launcher.bin: tools/mkassets.py Makefile $(wildcard assets/fonts/*)
	@mkdir -p build/assets
	python3 tools/mkassets.py $@ $(LAUNCHER_ASSETS)

build/assets/open.bin: tools/mkassets.py Makefile $(wildcard assets/fonts/*)
	@mkdir -p build/assets
	python3 tools/mkassets.py $@ --pages=40 $(OPEN_ASSETS)

build/boot.o: arch/boot.S $(USER_BINS) $(ASSET_BLOBS)
	@mkdir -p build
	$(CC) $(TARGET) -c $< -o $@

build/user/font.h: user/font5x7.txt tools/mkfont.py
	@mkdir -p build/user
	python3 tools/mkfont.py $< $@

build/user/%.elf: user/%.c user/lib.h user/gfx.h user/assets.h user/app.h user/fs.h user/proc.h user/elf.h user/date.h user/zone.h \
  user/prefs.h user/names.h user/user.ld build/user/font.h
	@mkdir -p build/user
	$(CC) $(UCFLAGS) $(USER_INCLUDES) -Ibuild/user -c $< -o build/user/$*.o
	$(LD) -T user/user.ld --gc-sections build/user/$*.o $(filter %.o,$^) -o $@

# This module precedes the boot manifest: it is part of the measured file server.
# Compile with the user ABI, without linking the kernel runtime or writable globals.
.lake/build/ir/LeanOS/FileAccess.c: LeanOS/FileAccess.lean
	lake build LeanOS.FileAccess:c

FS_LEAN_FLAGS := -DNDEBUG -Irt/include -I$(LEAN_HOME)/include
build/user/FileAccess.o: .lake/build/ir/LeanOS/FileAccess.c rt/include/lean/config.h rt/include/math.h
	@mkdir -p build/user
	$(CC) $(UCFLAGS) $(FS_LEAN_FLAGS) -ffunction-sections -fdata-sections -w -c $< -o $@

build/user/fs.elf: USER_INCLUDES := $(FS_LEAN_FLAGS)
build/user/fs.elf: build/user/FileAccess.o

# The USB driver includes its xHCI half (user/xhci.c), the Ethernet port's driver and the
# network stack.
build/user/usb.elf: user/xhci.c user/genet.c user/netstack.h user/net.h
build/user/launcher.elf: user/net.h
build/user/proc.elf: user/elfload.h user/net.h

# Programs that live on the SD card, not in the kernel image: stripped ELF files.
# What is on the card people use (sd-desktop.img and the Pi's), then what is on the card the
# tests boot with additional diagnostics and a smaller set of desktop apps.
CARD_PROGS := edit calc calendar paint view clock web sh bc kilo lua lynx
VIEW_SAMPLES := build/samples/sunset.ppm build/samples/colors.bmp
build/samples/%: tools/mksamples.py
	python3 $< $@
DESKTOP_FILES := build/progs/web.elf build/icons/web.icon build/progs/calc.elf build/icons/calc.icon $(VIEW_SAMPLES)
DESKTOP_SPEC = $(CARD_SPEC) apps/web/roots.bin=$(LYNX_DIR)/roots.bin $(foreach f,$(VIEW_SAMPLES),apps/view/$(notdir $(f))=$(f))
# The clock on the card people use is tty-clock; the tests' (user/progs/clock.c) logs what it shows.
CARD_ELF_clock := build/progs/tty-clock.elf
# The shell is dash. In bin/, for every program to start: the shell again, and sbase's tools.
CARD_ELF_sh := build/progs/dash.elf
SBASE_TOOLS := $(sort $(notdir $(basename $(wildcard third_party/sbase/*.c))))
# And leanos's own few: run, stop, ps, and the network's (user/posix/bin). TEST_TOOLS are on the tests' card alone.
TEST_TOOLS := fill verify
OWN_TOOLS := $(sort $(notdir $(basename $(wildcard user/posix/bin/*.c))))
# And bigger ones the shell runs: less, and Dropbear's ssh and what makes a key for it.
UNIX_TOOLS := less ssh dropbearkey
BIN_ELFS := $(SBASE_TOOLS:%=build/sbase/%.elf) $(OWN_TOOLS:%=build/own/%.elf) $(UNIX_TOOLS:%=build/unix/%.elf)
BIN_SPEC := bin/sh=build/progs/dash.elf bin/shrc=user/posix/dash/shrc $(foreach t,$(SBASE_TOOLS),bin/$(t)=build/sbase/$(t).elf) $(foreach t,$(OWN_TOOLS),bin/$(t)=build/own/$(t).elf) \
  $(foreach t,$(UNIX_TOOLS),bin/$(t)=build/unix/$(t).elf)
DISK_PROGS := hello clock tour bc snake life tiles fuzz edit lynx mines calendar view paint solitaire
DISK_ELFS := $(patsubst %,build/progs/%.elf,$(DISK_PROGS)) build/progs/kilo.elf build/progs/lua.elf build/progs/tty-clock.elf build/progs/dash.elf
CARD_SPEC = $(foreach p,$(CARD_PROGS),$(p)=$(or $(CARD_ELF_$(p)),build/progs/$(p).elf) $(p).icon=build/icons/$(p).icon)
build/progs/%.elf: user/progs/%.c user/lib.h user/gfx.h user/assets.h user/app.h user/ui.h user/date.h user/zone.h \
  user/user.ld build/user/font.h
	@mkdir -p build/progs
	$(CC) $(UCFLAGS) -Ibuild/user -c $< -o build/progs/$*.o
	$(LD) -T user/user.ld --gc-sections -z max-page-size=16 -z common-page-size=16 build/progs/$*.o -o $@
	$(LLVM)/llvm-strip $@

# Programs written for Unix, in C: musl (third_party/musl, tools/mkmusl.sh) and the runtime
# that answers its system calls (user/posix/leanos.c), linked by tools/mkposix.sh. They may
# use floating point and writable globals.
POSIX_CFLAGS := $(TARGET) -ffreestanding -nostdinc -fno-stack-protector -fno-pic -mno-outline-atomics \
  -fno-asynchronous-unwind-tables -Oz -flto -ffunction-sections -fdata-sections -Ibuild/musl/include
MUSL := build/musl/libc.a
POSIX := build/posix/leanos.o $(MUSL) user/posix/posix.ld user/posix/image.ld tools/mkposix.sh
MKPOSIX := LLVM=$(LLVM) LD=$(LD) tools/mkposix.sh
$(MUSL): tools/mkmusl.sh $(shell find third_party/musl user/posix/arch -type f)
	tools/mkmusl.sh $(CC) $(LLVM)/llvm-ar
build/posix/leanos.o: user/posix/leanos.c user/posix/screen.h user/proc.h user/zone.h user/date.h user/app.h user/fs.h user/lib.h user/gfx.h user/assets.h build/user/font.h $(MUSL)
	@mkdir -p build/posix
	$(CC) $(POSIX_CFLAGS) -Wall -Werror -Wno-unused-function -Ibuild/user -Ibuild/musl/arch/aarch64 -c $< -o $@
build/progs/cproc.elf: user/progs/cproc.c $(POSIX)
	$(MKPOSIX) cproc "$(POSIX_CFLAGS) -Wall" $<
build/progs/chello.elf: user/progs/chello.c $(POSIX)
	$(MKPOSIX) chello "$(POSIX_CFLAGS) -Wall" $<

build/progs/cnet.elf: user/progs/cnet.c $(POSIX)
	$(MKPOSIX) cnet "$(POSIX_CFLAGS) -Wall" $<

build/progs/kilo.elf: third_party/kilo/kilo.c user/posix/kilo.c $(POSIX)
	mkdir -p build/posix/kilo && cp user/posix/kilo.c build/posix/kilo/port.c
	$(MKPOSIX) kilo "$(POSIX_CFLAGS) -D__linux__ -w" $< build/posix/kilo/port.c

build/progs/lua.elf: $(wildcard third_party/lua/src/*.c third_party/lua/src/*.h) $(POSIX)
	$(MKPOSIX) lua "$(POSIX_CFLAGS) -w" $(sort $(filter third_party/lua/src/%.c,$^))

# bc, the calculator, without its translations and its reverse Polish half, dc.
build/posix/bc-text/%.c: tools/mkbctext.py third_party/bc/gen/lib.bc third_party/bc/gen/lib2.bc third_party/bc/gen/bc_help.txt
	@mkdir -p $(dir $@)
	python3 tools/mkbctext.py third_party/bc/gen/$(TEXT_$*) $@ $* $(LABEL_$*)
TEXT_bc_lib := lib.bc
TEXT_bc_lib2 := lib2.bc
TEXT_bc_help := bc_help.txt
LABEL_bc_lib := bc_lib_name
LABEL_bc_lib2 := bc_lib2_name
BC_TEXT := $(patsubst %,build/posix/bc-text/%.c,bc_lib bc_lib2 bc_help)
build/progs/bc.elf: $(wildcard third_party/bc/src/*.c third_party/bc/include/*.h) $(BC_TEXT) user/posix/bc.c $(POSIX)
	@mkdir -p build/posix/bc && cp user/posix/bc.c build/posix/bc/port.c
	$(MKPOSIX) bc "$(POSIX_CFLAGS) -w -Ithird_party/bc/include -DBC_ENABLED=1 -DDC_ENABLED=0 -DBC_ENABLE_NLS=0 -DBC_ENABLE_HISTORY=1 -DBC_ENABLE_EXTRA_MATH=1 -DBC_ENABLE_LIBRARY=0 \
	  -DBC_DEFAULT_BANNER=1 -DNDEBUG -DBUILD_TYPE=leanos -D_XOPEN_SOURCE=700 -D_BSD_SOURCE" \
	  $(sort $(filter third_party/bc/src/%.c,$^)) $(BC_TEXT) build/posix/bc/port.c

# dash, the shell. tools/mkdash.sh makes what its own build would.
DASH := third_party/dash/src
DASH_SRC := $(filter-out $(DASH)/mk%.c,$(wildcard $(DASH)/*.c)) $(wildcard $(DASH)/bltin/*.c)
build/dash/made/builtins.c: tools/mkdash.sh user/posix/dash/config.h $(wildcard $(DASH)/*) $(MUSL)
	tools/mkdash.sh build/dash $(CC)
build/progs/dash.elf: $(DASH_SRC) user/posix/dash/port.c build/dash/made/builtins.c $(POSIX)
	$(MKPOSIX) dash "$(POSIX_CFLAGS) -w -include user/posix/dash/config.h -DBSD=1 -DSHELL -Ibuild/dash/made -I$(DASH)" \
	  $(DASH_SRC) $(addprefix build/dash/made/,builtins.c init.c nodes.c signames.c syntax.c) user/posix/dash/port.c

# sbase: ls, cat, grep and the rest, a program each.
SB := third_party/sbase
SB_CFLAGS := $(POSIX_CFLAGS) -w -D_DEFAULT_SOURCE -D_BSD_SOURCE -D_XOPEN_SOURCE=700
SB_O := $(patsubst $(SB)/%.c,build/sbase/%.o,$(wildcard $(SB)/libutf/*.c $(SB)/libutil/*.c))
build/sbase/%.o: $(SB)/%.c $(wildcard $(SB)/*.h $(SB)/*/*.h) $(MUSL)
	@mkdir -p $(dir $@)
	$(CC) $(SB_CFLAGS) -c $< -o $@
build/sbase/lib.a: $(SB_O)
	$(LLVM)/llvm-ar rcs $@ $^
build/sbase/%.elf: $(SB)/%.c build/sbase/lib.a $(wildcard $(SB)/*.h) $(POSIX)
	OUT=build/sbase/$*/$*.elf LIBS=build/sbase/lib.a $(MKPOSIX) $* "$(SB_CFLAGS)" $<
	@cp build/sbase/$*/$*.elf $@
build/own/%.elf: user/posix/bin/%.c user/posix/bin/net.h $(POSIX)
	OUT=build/own/$*/$*.elf $(MKPOSIX) $* "$(POSIX_CFLAGS) -Wall -Werror" $<
	@cp build/own/$*/$*.elf $@
build/own/%.elf: user/posix/test/%.c $(POSIX)
	OUT=build/own/$*/$*.elf $(MKPOSIX) $* "$(POSIX_CFLAGS) -Wall -Werror" $<
	@cp build/own/$*/$*.elf $@

# ncurses, for programs that draw all over their window; and tty-clock, which on the card is clock.
NC := third_party/ncurses
NC_CFLAGS := $(POSIX_CFLAGS) -w -DHAVE_CONFIG_H -DNDEBUG -D_DEFAULT_SOURCE -D_XOPEN_SOURCE=600 -I$(NC)/generated -I$(NC)/include -I$(NC)/ncurses
NC_SRC := $(wildcard $(NC)/ncurses/*/*.c $(NC)/generated/*.c)
NC_O := $(patsubst $(NC)/%.c,build/ncurses/%.o,$(NC_SRC))
build/ncurses/%.o: $(NC)/%.c $(wildcard $(NC)/*/*.h) $(MUSL)
	@mkdir -p $(dir $@)
	$(CC) $(NC_CFLAGS) -c $< -o $@
build/ncurses/libncurses.a: $(NC_O)
	$(LLVM)/llvm-ar rcs $@ $^
build/progs/tty-clock.elf: third_party/tty-clock/ttyclock.c third_party/tty-clock/ttyclock.h user/posix/tty-clock.c \
  build/ncurses/libncurses.a $(POSIX)
	@mkdir -p build/posix/tty-clock/include && cp user/posix/tty-clock.c build/posix/tty-clock/port.c
	@cp $(NC)/generated/curses.h build/posix/tty-clock/include/ncurses.h
	LIBS=build/ncurses/libncurses.a $(MKPOSIX) tty-clock "$(POSIX_CFLAGS) -w -D_GNU_SOURCE -Ibuild/posix/tty-clock/include \
	  -I$(NC)/generated" $< build/posix/tty-clock/port.c

# less, the pager (tools/less-config.sh made third_party/less).
LESS := third_party/less
build/unix/less.elf: $(wildcard $(LESS)/*.c $(LESS)/*.h $(LESS)/*/*.h $(LESS)/*.uni $(LESS)/*.inc) build/ncurses/libncurses.a $(POSIX)
	OUT=build/unix/less/less.elf LIBS=build/ncurses/libncurses.a $(MKPOSIX) less "$(POSIX_CFLAGS) -w -D_GNU_SOURCE -DBINDIR=\"/bin\" -DSYSDIR=\"/bin\" \
	  -I$(LESS)/generated -I$(LESS) -I$(NC)/generated" $(sort $(wildcard $(LESS)/*.c))
	@cp build/unix/less/less.elf $@

# ssh: Dropbear's client (tools/dropbear-config.sh made third_party/dropbear).
DB := third_party/dropbear
DB_CFLAGS = $(POSIX_CFLAGS) -w -DLOCALOPTIONS_H_EXISTS=1 -DDROPBEAR_CLIENT -Iuser/posix/dropbear -I$(DB)/generated -I$(DB)/src \
  -I$(DB)/libtomcrypt/src/headers -I$(DB)/libtommath
DB_TOM := $(patsubst %.c,build/dropbear/%.o,$(shell cat $(DB)/generated/libtom.txt))
DB_CLI := $(filter-out cli-main,$(basename $(notdir $(wildcard $(DB)/src/cli-*.c))))
DB_KEY := dropbearkey
DB_COMMON := $(filter-out cli-main $(DB_CLI) $(DB_KEY),$(basename $(notdir $(wildcard $(DB)/src/*.c))))
DB_HEADERS := $(shell find $(DB) -name '*.h') $(wildcard user/posix/dropbear/*.h)
$(DB_TOM): build/dropbear/%.o: $(DB)/%.c $(DB_HEADERS) $(POSIX)
	@mkdir -p $(dir $@)
	$(CC) $(DB_CFLAGS) -DLTC_SOURCE -c $< -o $@
build/dropbear/src/%.o: $(DB)/src/%.c $(DB_HEADERS) $(POSIX)
	@mkdir -p $(dir $@)
	$(CC) $(DB_CFLAGS) $(if $(filter cli-main,$*),-Dmain=dropbear_ssh) -c $< -o $@
build/dropbear/common.a: $(DB_COMMON:%=build/dropbear/src/%.o) $(DB_TOM)
	@rm -f $@
	$(LLVM)/llvm-ar rcs $@ $^
build/unix/ssh.elf: user/posix/dropbear/ssh.c user/posix/dropbear/port.c build/dropbear/src/cli-main.o $(DB_CLI:%=build/dropbear/src/%.o) build/dropbear/common.a
	OUT=build/unix/ssh/ssh.elf LIBS="$(filter %.o %.a,$^)" $(MKPOSIX) ssh "$(DB_CFLAGS)" $(filter user/%.c,$^)
	@cp build/unix/ssh/ssh.elf $@
build/unix/dropbearkey.elf: user/posix/dropbear/port.c build/dropbear/src/dropbearkey.o build/dropbear/common.a
	OUT=build/unix/dropbearkey/dropbearkey.elf LIBS="$(filter %.o %.a,$^)" $(MKPOSIX) dropbearkey "$(DB_CFLAGS)" $<
	@cp build/unix/dropbearkey/dropbearkey.elf $@

# https for a program written for Unix (user/posix/tls.h): BearSSL (third_party/bearssl, unchanged,
# the files it needs), checking servers against Mozilla's roots (third_party/roots): a file on
# the card, whose hash is built into the program (tools/mkroots.py).
BEAR := third_party/bearssl
BEAR_O := $(patsubst $(BEAR)/src/%.c,build/bearssl/%.o,$(shell find $(BEAR)/src -name '*.c'))
build/bearssl/%.o: $(BEAR)/src/%.c $(wildcard $(BEAR)/inc/*.h) $(wildcard $(BEAR)/src/*.h) $(MUSL)
	@mkdir -p $(dir $@)
	$(CC) $(POSIX_CFLAGS) -fmerge-all-constants -I$(BEAR)/inc -I$(BEAR)/src -c $< -o $@

# Lynx, the web browser. test/https.sh builds one of its own, with a root it made, by setting
# ROOTS and LYNX_DIR.
ROOTS ?= third_party/roots/cacert.pem
LYNX_DIR ?= build/lynx
LYNX := third_party/lynx
LYNX_LIB := $(LYNX)/WWW/Library/Implementation
LYNX_CFLAGS := $(POSIX_CFLAGS) -w -DHAVE_CONFIG_H -DUSE_SSL -D_GNU_SOURCE -Iuser/posix/lynx -Iuser/posix -Ibuild/lynx-obj/include \
  -I$(NC)/generated -I$(LYNX)/generated -I$(LYNX)/generated/chrtrans -I$(LYNX)/src -I$(LYNX)/src/chrtrans -I$(LYNX_LIB) -I$(LYNX)
LYNX_O := $(patsubst $(LYNX)/%.c,build/lynx-obj/%.o,$(wildcard $(LYNX)/src/*.c $(LYNX_LIB)/*.c))
build/lynx-obj/include/ncurses.h: $(NC)/generated/curses.h
	@mkdir -p $(dir $@)
	cp $< $@
build/lynx-obj/%.o: $(LYNX)/%.c $(shell find $(LYNX) -name '*.h') $(wildcard user/posix/lynx/*.h) build/lynx-obj/include/ncurses.h $(MUSL)
	@mkdir -p $(dir $@)
	$(CC) $(LYNX_CFLAGS) -c $< -o $@
$(LYNX_DIR)/roots.h: $(LYNX_DIR)/roots.bin
$(LYNX_DIR)/roots.bin: tools/mkroots.py $(ROOTS)
	@mkdir -p $(LYNX_DIR)
	python3 tools/mkroots.py $(ROOTS) $@ $(LYNX_DIR)/roots.h
$(LYNX_DIR)/lynx.elf: user/posix/lynx/port.c user/posix/tls.c user/posix/tls.h $(LYNX_DIR)/roots.h $(LYNX_O) $(BEAR_O) \
  build/ncurses/libncurses.a $(POSIX)
	OUT=$@ LIBS="$(LYNX_O) $(BEAR_O) build/ncurses/libncurses.a" $(MKPOSIX) lynx "$(LYNX_CFLAGS) -Wall -I$(BEAR)/inc -I$(LYNX_DIR)" \
	  user/posix/lynx/port.c user/posix/tls.c
build/progs/lynx.elf: $(LYNX_DIR)/lynx.elf
	@mkdir -p build/progs
	cp $< $@
# Graphical Web is a separate user-mode app. It shares only the TLS port and root list with Lynx.
WEB_C := user/posix/web/web.c user/posix/web/http.c user/posix/web/images.c user/posix/tls.c
$(LYNX_DIR)/web/web.elf: $(WEB_C) user/posix/web/http.h user/posix/tls.h user/ui.h third_party/stb/stb_image.h $(LYNX_DIR)/roots.h $(BEAR_O) $(POSIX)
	OUT=$@ LIBS="$(BEAR_O)" $(MKPOSIX) web "$(POSIX_CFLAGS) -Wall -D_GNU_SOURCE -Iuser/posix -I$(BEAR)/inc -I$(LYNX_DIR) -Ibuild/user" $(WEB_C)
build/progs/web.elf: $(LYNX_DIR)/web/web.elf
	@mkdir -p build/progs
	cp $< $@
LYNX_CARD := $(LYNX_DIR)/roots.bin user/posix/lynx/lynx.cfg user/posix/lynx/start.html
LYNX_SPEC := $(foreach f,$(LYNX_CARD),apps/lynx/$(notdir $(f))=$(f))

# The self-test (user/progs/selftest.c): on the self-test card only (make pi-selftest), but
# built and measured with the rest, so it is always known to build and to fit.
SELFTEST_ELF := build/progs/selftest.elf

# Each program's code against its 64 KiB code run (tools/codesize.py): printed whenever a
# program changes, and an error if one is over (the linker checks it too, user/user.ld).
build/codesize.txt: tools/codesize.py $(USER_BINS) $(DISK_ELFS) build/progs/calc.elf $(SELFTEST_ELF)
	@python3 tools/codesize.py $@ $(USER_BINS:.bin=.elf) $(DISK_ELFS) build/progs/calc.elf $(SELFTEST_ELF)

# A card with welcome.txt and the programs, the way the tests boot (tools/mksd.py).
DISK_DOCS := guide.txt

# Each program's icon, NAME.icon beside it on the card, 56 px. The system's own set is drawn in
# assets/icons/src (tools/mkicons.sh makes the PNGs); the tests' programs have Fluent Emoji.
ICON_SRC_tour := shield_3d
ICON_SRC_bc := calculator
ICON_SRC_calc := calculator
ICON_SRC_snake := snake_3d
ICON_SRC_life := seedling_3d
ICON_SRC_tiles := game_die_3d
ICON_SRC_clock := clock
ICON_SRC_hello := waving_hand_3d_default
ICON_SRC_fuzz := lady_beetle_3d
ICON_SRC_edit := editor
ICON_SRC_kilo := editor
ICON_SRC_lua := lua
ICON_SRC_lynx := web
ICON_SRC_web := web
ICON_SRC_sh := shell
ICON_SRC_mines := bomb_3d
ICON_SRC_calendar := spiral_calendar_3d
ICON_SRC_view := framed_picture_3d
ICON_SRC_paint := artist_palette_3d
ICON_SRC_solitaire := joker_3d
ICON_SRC_selftest := lady_beetle_3d
DISK_ICONS := $(patsubst %,build/icons/%.icon,$(DISK_PROGS)) build/icons/kilo.icon build/icons/lua.icon build/icons/sh.icon
build/icons/%.icon: tools/mkicon.py tools/mkassets.py Makefile $(wildcard assets/icons/*.png)
	@mkdir -p build/icons
	python3 tools/mkicon.py $@ assets/icons/$(ICON_SRC_$*).png 56
# The card people use: CARD_PROGS, and startup.txt. The tests boot the plain card, so they see the system as it starts with nothing
# asked of it.
build/sd-desktop.img: $(DESKTOP_FILES) tools/mksd.py $(DISK_ELFS) $(DISK_ICONS) $(patsubst %,docs/card/%,$(DISK_DOCS)) docs/card/startup.txt \
  $(LYNX_CARD) $(BIN_ELFS) user/posix/dash/shrc
	python3 tools/mksd.py $@ $(DESKTOP_SPEC) $(BIN_SPEC) $(foreach d,$(DISK_DOCS),$(d)=docs/card/$(d)) \
	  startup.txt=docs/card/startup.txt $(LYNX_SPEC)
# For test/shell.sh: the programs on that card.
shell-card-spec:
	@echo $(CARD_SPEC) $(BIN_SPEC)
TEST_ELFS := $(TEST_TOOLS:%=build/own/%.elf)
TEST_BIN_SPEC = $(subst user/posix/dash/shrc,test/shrc,$(BIN_SPEC)) $(foreach t,$(TEST_TOOLS),bin/$(t)=build/own/$(t).elf)
TEST_SHELL_SPEC = sh=build/progs/dash.elf sh.icon=build/icons/sh.icon $(TEST_BIN_SPEC)
# For test/mkcard.py.
test-shell-spec:
	@echo $(TEST_SHELL_SPEC)
build/sd-template.img: tools/mksd.py $(DISK_ELFS) $(DISK_ICONS) $(patsubst %,docs/card/%,$(DISK_DOCS)) $(LYNX_CARD) $(BIN_ELFS) $(TEST_ELFS) test/shrc
	python3 tools/mksd.py $@ $(foreach p,$(DISK_PROGS),$(p)=build/progs/$(p).elf) \
	  $(foreach p,$(DISK_PROGS),$(p).icon=build/icons/$(p).icon) $(foreach d,$(DISK_DOCS),$(d)=docs/card/$(d)) $(LYNX_SPEC) \
	  $(TEST_SHELL_SPEC)

# An SD card image a Raspberry Pi 4 boots (tools/mkpiimage.py); the firmware files come from
# tools/fetch-firmware.sh, which you run once.
pi-image: $(DESKTOP_FILES) build/pi/kernel8.img $(BIN_ELFS) $(DISK_ELFS) $(DISK_ICONS) $(LYNX_CARD) tools/mkpiimage.py tools/mksd.py
	python3 tools/mkpiimage.py build/leanos-pi4.img --kernel build/pi/kernel8.img \
	  $(DESKTOP_SPEC) $(BIN_SPEC) \
	  $(foreach d,$(DISK_DOCS),$(d)=docs/card/$(d)) startup.txt=docs/card/startup.txt $(LYNX_SPEC)

# The kernel for a real Pi: the same, except that switching off halts instead of ending the
# emulator through semihosting (a Pi has no debugger to take that call), and the green LED
# shows the boot (arch/bootcon.c: on while booting, a panic blinks its step).
PI_C := kmain bootcon rng
build/pi/%.o: arch/%.c arch/arch.h arch/bootcon.h arch/xhci.h arch/genet.h build/user/font.h
	@mkdir -p build/pi
	$(CC) $(filter-out -DLEANOS_QEMU,$(CFLAGS)) -Ibuild/user -Wall -Werror -c $< -o $@

PI_ARCH_O := $(filter-out $(PI_C:%=build/%.o),$(ARCH_O)) $(PI_C:%=build/pi/%.o)
build/pi/kernel8.img: $(PI_ARCH_O) $(INIT_O) arch/kernel.ld
	$(LD) -T arch/kernel.ld --gc-sections $(PI_ARCH_O) $(INIT_O) -o build/pi/leanos.elf
	$(OBJCOPY) -O binary build/pi/leanos.elf $@

# The first-boot kernel (LEANOS_BRINGUP): the Pi's, and before each boot step the LED blinks
# the step's number; each step line says how long the step before took, and the firmware's
# board and clock readings are printed. The blinks add about 40 s to the boot, so it is a
# build of its own, never the normal image. Its config.txt is the normal card's (mkpiimage.py
# --bringup), with the firmware's own log on the serial console always on.
build/pi-bringup/%.o: arch/%.c arch/arch.h arch/bootcon.h arch/xhci.h arch/genet.h build/user/font.h
	@mkdir -p build/pi-bringup
	$(CC) $(filter-out -DLEANOS_QEMU,$(CFLAGS)) -DLEANOS_BRINGUP -Ibuild/user -Wall -Werror -c $< -o $@

BRINGUP_ARCH_O := $(filter-out $(PI_C:%=build/%.o),$(ARCH_O)) $(PI_C:%=build/pi-bringup/%.o)
build/pi-bringup/kernel8.img: $(BRINGUP_ARCH_O) $(INIT_O) arch/kernel.ld
	$(LD) -T arch/kernel.ld --gc-sections $(BRINGUP_ARCH_O) $(INIT_O) -o build/pi-bringup/leanos.elf
	$(OBJCOPY) -O binary build/pi-bringup/leanos.elf $@

pi-bringup: $(DESKTOP_FILES) build/pi-bringup/kernel8.img $(BIN_ELFS) $(DISK_ELFS) $(DISK_ICONS) $(LYNX_CARD) tools/mkpiimage.py tools/mksd.py
	python3 tools/mkpiimage.py build/leanos-pi4-bringup.img --kernel build/pi-bringup/kernel8.img --bringup \
	  $(DESKTOP_SPEC) $(BIN_SPEC) \
	  $(foreach d,$(DISK_DOCS),$(d)=docs/card/$(d)) startup.txt=docs/card/startup.txt $(LYNX_SPEC)

# The self-test card: the bring-up card (its kernel and config.txt: the firmware's log, LED
# codes, step times, more of the board), with selftest first on the data partition (the first
# program on Apps' first page) and a startup.txt that opens Apps and then selftest, in front. The
# variables are for test/selftest.sh, which builds the same card with QEMU's kernel and
# stand-in firmware and boots it.
SELFTEST_IMG ?= build/leanos-pi4-selftest.img
SELFTEST_KERNEL ?= build/pi-bringup/kernel8.img
SELFTEST_FIRMWARE ?= build/firmware
pi-selftest: $(DESKTOP_FILES) $(SELFTEST_KERNEL) $(BIN_ELFS) $(SELFTEST_ELF) build/icons/selftest.icon $(DISK_ELFS) $(DISK_ICONS) \
  $(LYNX_CARD) docs/card/startup-selftest.txt tools/mkpiimage.py tools/mksd.py
	python3 tools/mkpiimage.py $(SELFTEST_IMG) --kernel $(SELFTEST_KERNEL) --firmware $(SELFTEST_FIRMWARE) --selftest \
	  selftest=$(SELFTEST_ELF) selftest.icon=build/icons/selftest.icon \
	  $(DESKTOP_SPEC) $(BIN_SPEC) \
	  $(foreach d,$(DISK_DOCS),$(d)=docs/card/$(d)) startup.txt=docs/card/startup-selftest.txt $(LYNX_SPEC)

build/user/%.bin: build/user/%.elf
	$(OBJCOPY) -O binary $< $@

build/leanos.elf: $(ARCH_O) $(INIT_O) arch/kernel.ld
	$(LD) -T arch/kernel.ld --gc-sections $(ARCH_O) $(INIT_O) -o $@
	@$(LLVM)/llvm-size $@

# The raw image the Pi firmware (and QEMU's raspi4b) loads at 0x80000.
build/kernel8.img: build/leanos.elf
	$(OBJCOPY) -O binary $< $@

# The SD card: a 16 MiB image, made once and kept, so files survive a reboot.
SD_IMAGE := build/sd.img
$(SD_IMAGE): build/sd-desktop.img
	cp build/sd-desktop.img $@

QEMU_ARGS := -M raspi4b -display none -serial stdio -semihosting -kernel build/kernel8.img \
  -drive if=sd,format=raw,file=$(SD_IMAGE) -device usb-net,netdev=n0 -netdev user,id=n0

run: build/kernel8.img $(SD_IMAGE)
	$(QEMU) $(QEMU_ARGS)

# The kernel stack's worst case, from the code (tools/stackcheck.py): every C file of the kernel
# compiled again into build/stack/ with the same flags and -fstack-usage, so clang writes each
# function's frame size beside the object (NAME.su). The tool checks each object has the same
# code as the shipped one, then walks the call graph of build/leanos.elf. test/stackcheck.sh
# runs it as part of `make test`.
STACK_O := $(patsubst build/%,build/stack/%,$(filter-out build/boot.o,$(ARCH_O))) \
  $(patsubst build/c/%,build/stack/%,$(INIT_O))

build/stack/Kernel.o: $(KERNEL_LEAN_C)
	@mkdir -p $(dir $@)
	$(CC) $(LEANC_FLAGS) -fstack-usage -c $< -o $@

build/stack/Manifest.o: $(MANIFEST_LEAN_C)
	@mkdir -p $(dir $@)
	$(CC) $(LEANC_FLAGS) -fstack-usage -c $< -o $@

build/stack/Init_%.o: build/c/Init_%.c
	@mkdir -p $(dir $@)
	$(CC) $(LEANC_FLAGS) -fstack-usage -c $< -o $@

build/stack/%.o: arch/%.c arch/arch.h arch/bootcon.h arch/xhci.h arch/genet.h build/user/font.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Ibuild/user -Wall -Werror -fstack-usage -c $< -o $@

build/stack/%.o: rt/%.c arch/arch.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Wall -Wno-unused-parameter -fstack-usage -c $< -o $@

stackcheck: build/leanos.elf $(STACK_O)
	python3 tools/stackcheck.py --self-test

# The tests run several at once (JOBS=N: at most N; JOBS=1: one after the other), each in
# its own folder, build/test/NAME, where its output stays (test/all.py).
test: all
	./test/all.py

# Break the kernel in known ways and check the proofs catch every one (slow).
mutants:
	./test/mutants.sh

clean:
	rm -rf build .lake/build
.SECONDARY:
