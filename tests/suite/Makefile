# tests/suite: deko3d_test.nro, every check in one program. The t_*.c checks record deko3d calls in capture mode
# (dkCmdBufBeginCaptureCmds) and check the command words; the gpu_*.c checks run on the GPU (copies, clears, draws,
# compute, sparse memory, a swapchain on the default window). Linked against this tree's lib/libdeko3dd.a, the debug
# library, which checks each call's input (build the library first); an error it reports ends the check that made it.
# The shaders in shaders/ are compiled with devkitPro's uam. The NRO writes one line a check, then a summary, with
# svcOutputDebugString and to sdmc:/switch/deko3d_test/<name of the NRO>.txt, then shows the summary and the failed
# checks until + is pressed, and returns 1 when a check failed. Run it on the console.
ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO in your environment. export DEVKITPRO=<path to>/devkitpro")
endif
include $(DEVKITPRO)/libnx/switch_rules

TOP     := $(abspath $(CURDIR)/../..)
BUILD   := build
UAM     ?= $(DEVKITPRO)/tools/bin/uam
ARCH    := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
CFLAGS  := $(ARCH) -g -O2 -Wall -Wextra -Werror -std=gnu11 -D__SWITCH__ -I$(TOP)/include -I$(LIBNX)/include -I$(BUILD)
LDFLAGS := $(ARCH) -specs=$(LIBNX)/switch.specs -g
LIBS    := -L$(TOP)/lib -ldeko3dd -L$(LIBNX)/lib -lnx -lm

CFILES  := $(sort $(wildcard source/*.c))
OFILES  := $(patsubst source/%.c,$(BUILD)/%.o,$(CFILES))
SHADERS := $(sort $(wildcard shaders/*))
DKSH    := $(patsubst shaders/%,$(BUILD)/%.dksh,$(SHADERS))
stage    = $(patsubst .%,%,$(suffix $(1)))

.DEFAULT_GOAL := all
.PHONY: all clean FORCE

# The library is always brought up to date first (its own make decides what to rebuild), so the NRO never links an
# old one
$(TOP)/lib/libdeko3dd.a: FORCE
	@$(MAKE) --no-print-directory -C $(TOP) lib/libdeko3dd.a
all: deko3d_test.nro

$(BUILD)/%.dksh: shaders/%
	@mkdir -p $(BUILD)
	$(UAM) -s $(call stage,$<) -o $@ $<

# shaders.h names each DKSH as <file name with dots as underscores>_dksh, e.g. rect_vert_dksh
$(BUILD)/shaders.o $(BUILD)/shaders.h: $(DKSH)
	cd $(BUILD) && bin2s -a 256 -H shaders.h $(notdir $(DKSH)) > shaders.s && $(CC) $(ARCH) -c shaders.s -o shaders.o

$(BUILD)/%.o: source/%.c source/suite.h $(BUILD)/shaders.h $(TOP)/include/deko3d.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

deko3d_test.elf: $(OFILES) $(BUILD)/shaders.o $(TOP)/lib/libdeko3dd.a
	$(CC) $(LDFLAGS) $(OFILES) $(BUILD)/shaders.o $(LIBS) -o $@

deko3d_test.nacp:
	nacptool --create "deko3d_test" "deko3d" "1.0.0" $@

deko3d_test.nro: deko3d_test.elf deko3d_test.nacp
	elf2nro $< $@ --nacp=deko3d_test.nacp

clean:
	rm -rf $(BUILD) deko3d_test.elf deko3d_test.nacp deko3d_test.nro
