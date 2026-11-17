# Builds the E2E native fixture apps against the public SDK (sdk/native):
# native_api_probe (api_probe.c), native_leaky (leaky.c),
# native_pad_probe (pad_probe.c: the gbc / c64 gamepad adapters),
# native_nopoll (nopoll.c: no sys->poll() for 4 s), native_drawfps
# (drawfps.c: perf->drawFPS under Show FPS) and native_exit_probe
# (exit_probe.c: ends only on shouldExit), native_level_probe (level_probe.c:
# logs every change of the held masks) and native_fidelity (fidelity_probe.c:
# one API or emulated-machine behaviour per mode, chosen by the app name),
# native_gfx3d (gfx3d_probe.c: the 3D table, one behaviour per mode, chosen by the
# app name), native_libc (libc_probe.c, sdk/native/stubs.c: the C library recipe)
# native_open_probe (open_probe.c: sys->openFile/openedFile/wasReturned, one
# behaviour per mode, chosen by the app name)
# and native_cpp (cpp_probe.cpp: the C++ the docs describe).
# The outputs are committed so the E2E job needs no ARM toolchain; rebuild
# and commit them whenever sdk/native/os.h changes, and the pad probe also
# whenever apps/gbc/input.[ch] or apps/c64/pad_input.h changes:
#
#   make -C tests/e2e/native
#
# CI's native-sdk job runs this too (into a scratch dir), so the SDK header
# always compiles.

SDK     ?= ../../../sdk/native
OUT     ?= ../apps/native_api_probe
LEAKY   ?= ../apps/native_leaky
PADPROBE ?= ../fixtures/native_pad_probe
NOPOLL   ?= ../fixtures/native_nopoll
DRAWFPS  ?= ../fixtures/native_drawfps
EXITPROBE ?= ../fixtures/native_exit_probe
LEVELPROBE ?= ../fixtures/native_level_probe
FIDELITY ?= ../fixtures/native_fidelity
GFX3D    ?= ../fixtures/native_gfx3d
LIBC     ?= ../fixtures/native_libc
CPPPROBE ?= ../fixtures/native_cpp
OPENPROBE ?= ../fixtures/native_open_probe
GAMES  ?= ../../../apps
CC       = arm-none-eabi-gcc
CXX      = arm-none-eabi-g++
CFLAGS   = -mcpu=cortex-m33 -mthumb -fpie -fno-plt \
           -ffunction-sections -fdata-sections -Os \
           -Wall -Wextra -Werror -I$(SDK)
LDFLAGS  = -T $(SDK)/linker.ld -Wl,--entry=picodeck_main -Wl,-pie \
           -Wl,--gc-sections -Wl,--no-warn-rwx-segments \
           -nostartfiles -nodefaultlibs -Wl,--build-id=none

.PHONY: all clean
all: $(OUT)/main.elf $(LEAKY)/main.elf $(PADPROBE)/main.elf $(NOPOLL)/main.elf \
     $(DRAWFPS)/main.elf $(EXITPROBE)/main.elf $(LEVELPROBE)/main.elf \
     $(FIDELITY)/main.elf $(GFX3D)/main.elf $(LIBC)/main.elf $(CPPPROBE)/main.elf $(OPENPROBE)/main.elf

$(OUT)/main.elf: api_probe.c $(SDK)/os.h $(SDK)/app_abi.h $(SDK)/linker.ld
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) api_probe.c $(LDFLAGS) -o $@

$(LEAKY)/main.elf: leaky.c $(SDK)/os.h $(SDK)/app_abi.h $(SDK)/linker.ld
	@mkdir -p $(LEAKY)
	$(CC) $(CFLAGS) leaky.c $(LDFLAGS) -o $@

# Built from the games' own adapters (apps/gbc/input.c, apps/c64/pad_input.h).
$(PADPROBE)/main.elf: pad_probe.c $(GAMES)/gbc/input.c $(GAMES)/gbc/input.h $(GAMES)/c64/pad_input.h $(SDK)/os.h $(SDK)/app_abi.h $(SDK)/linker.ld
	@mkdir -p $(PADPROBE)
	$(CC) $(CFLAGS) -I$(GAMES)/gbc -I$(GAMES)/c64 pad_probe.c $(GAMES)/gbc/input.c $(LDFLAGS) -o $@

$(NOPOLL)/main.elf: nopoll.c $(SDK)/os.h $(SDK)/app_abi.h $(SDK)/linker.ld
	@mkdir -p $(NOPOLL)
	$(CC) $(CFLAGS) nopoll.c $(LDFLAGS) -o $@

$(DRAWFPS)/main.elf: drawfps.c $(SDK)/os.h $(SDK)/app_abi.h $(SDK)/linker.ld
	@mkdir -p $(DRAWFPS)
	$(CC) $(CFLAGS) drawfps.c $(LDFLAGS) -o $@

$(EXITPROBE)/main.elf: exit_probe.c $(SDK)/os.h $(SDK)/app_abi.h $(SDK)/linker.ld
	@mkdir -p $(EXITPROBE)
	$(CC) $(CFLAGS) exit_probe.c $(LDFLAGS) -o $@

$(LEVELPROBE)/main.elf: level_probe.c $(SDK)/os.h $(SDK)/app_abi.h $(SDK)/linker.ld
	@mkdir -p $(LEVELPROBE)
	$(CC) $(CFLAGS) level_probe.c $(LDFLAGS) -o $@

# -fno-delete-null-pointer-checks, -Wno-array-bounds: the fault modes
# dereference NULL and fixed addresses on purpose.
$(FIDELITY)/main.elf: fidelity_probe.c $(SDK)/os.h $(SDK)/app_abi.h $(SDK)/linker.ld
	@mkdir -p $(FIDELITY)
	$(CC) $(CFLAGS) -fno-delete-null-pointer-checks -Wno-array-bounds fidelity_probe.c $(LDFLAGS) -o $@

$(GFX3D)/main.elf: gfx3d_probe.c $(SDK)/os.h $(SDK)/app_abi.h $(SDK)/linker.ld
	@mkdir -p $(GFX3D)
	$(CC) $(CFLAGS) gfx3d_probe.c $(LDFLAGS) -o $@

# -Wl,--gc-sections keeps only the newlib functions the probe reaches.
$(LIBC)/main.elf: libc_probe.c $(SDK)/stubs.c $(SDK)/os.h $(SDK)/app_abi.h $(SDK)/linker.ld
	@mkdir -p $(LIBC)
	$(CC) $(CFLAGS) -fno-builtin libc_probe.c $(SDK)/stubs.c $(LDFLAGS) -lc -lm -lgcc -o $@

$(OPENPROBE)/main.elf: open_probe.c $(SDK)/os.h $(SDK)/app_abi.h $(SDK)/linker.ld
	@mkdir -p $(OPENPROBE)
	$(CC) $(CFLAGS) open_probe.c $(LDFLAGS) -o $@

$(CPPPROBE)/main.elf: cpp_probe.cpp $(SDK)/os.h $(SDK)/terminal.h $(SDK)/app_abi.h $(SDK)/linker.ld
	@mkdir -p $(CPPPROBE)
	$(CXX) $(CFLAGS) -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-use-cxa-atexit \
	    cpp_probe.cpp $(LDFLAGS) -o $@

clean:
	rm -f $(OUT)/main.elf $(LEAKY)/main.elf $(PADPROBE)/main.elf $(NOPOLL)/main.elf \
	      $(DRAWFPS)/main.elf $(EXITPROBE)/main.elf $(LEVELPROBE)/main.elf \
	      $(FIDELITY)/main.elf $(GFX3D)/main.elf $(LIBC)/main.elf $(CPPPROBE)/main.elf \
	      $(OPENPROBE)/main.elf
