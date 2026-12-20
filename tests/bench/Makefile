# tests/bench: deko3d_bench.nro, measurements rather than checks: the CPU cost of recording commands and the GPU time
# of clears (fast clear values or not), fill rate, ALU and texture throughput, Zcull with and without saved data, and
# many draws against one multi-draw. GPU times come from timestamp reports, CPU times from the system tick. Linked
# against this tree's lib/libdeko3d.a (the release library, as programs ship); the shaders are compiled with
# devkitPro's uam (UAM= picks another one, to compare compilers). It writes its lines to
# sdmc:/switch/deko3d_test/<name of the NRO>.txt and shows them until + is pressed. Run it on the console.
ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO in your environment. export DEVKITPRO=<path to>/devkitpro")
endif
include $(DEVKITPRO)/libnx/switch_rules

TOP     := $(abspath $(CURDIR)/../..)
BUILD   := build
UAM     ?= $(DEVKITPRO)/tools/bin/uam
# rect.vert is also built with this one (rect.vert.ref.dksh), to compare the draw rate of both compilers' code
UAM_REF ?= $(DEVKITPRO)/tools/bin/uam
ARCH    := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
CFLAGS  := $(ARCH) -g -O2 -Wall -Wextra -Werror -std=gnu11 -D__SWITCH__ -I$(TOP)/include -I$(LIBNX)/include -I$(BUILD)
LDFLAGS := $(ARCH) -specs=$(LIBNX)/switch.specs -g
LIBS    := -L$(TOP)/lib -ldeko3d -L$(LIBNX)/lib -lnx -lm

CFILES  := $(sort $(wildcard source/*.c))
OFILES  := $(patsubst source/%.c,$(BUILD)/%.o,$(CFILES))
SHADERS := $(sort $(wildcard shaders/*))
DKSH    := $(patsubst shaders/%,$(BUILD)/%.dksh,$(SHADERS)) $(BUILD)/rect.vert.ref.dksh
stage    = $(patsubst .%,%,$(suffix $(1)))

.DEFAULT_GOAL := all
.PHONY: all clean FORCE

# The library is always brought up to date first (its own make decides what to rebuild), so the NRO never links an
# old one
$(TOP)/lib/libdeko3d.a: FORCE
	@$(MAKE) --no-print-directory -C $(TOP) lib/libdeko3d.a
all: deko3d_bench.nro

$(BUILD)/rect.vert.ref.dksh: shaders/rect.vert
	@mkdir -p $(BUILD)
	$(UAM_REF) -s vert -o $@ $<

$(BUILD)/%.dksh: shaders/%
	@mkdir -p $(BUILD)
	$(UAM) -s $(call stage,$<) -o $@ $<

# shaders.h names each DKSH as <file name with dots as underscores>_dksh, e.g. rect_vert_dksh
$(BUILD)/shaders.o $(BUILD)/shaders.h: $(DKSH)
	cd $(BUILD) && bin2s -a 256 -H shaders.h $(notdir $(DKSH)) > shaders.s && $(CC) $(ARCH) -c shaders.s -o shaders.o

$(BUILD)/%.o: source/%.c $(BUILD)/shaders.h $(TOP)/include/deko3d.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

deko3d_bench.elf: $(OFILES) $(BUILD)/shaders.o $(TOP)/lib/libdeko3d.a
	$(CC) $(LDFLAGS) $(OFILES) $(BUILD)/shaders.o $(LIBS) -o $@

deko3d_bench.nacp:
	nacptool --create "deko3d_bench" "deko3d" "1.0.0" $@

deko3d_bench.nro: deko3d_bench.elf deko3d_bench.nacp
	elf2nro $< $@ --nacp=deko3d_bench.nacp

clean:
	rm -rf $(BUILD) deko3d_bench.elf deko3d_bench.nacp deko3d_bench.nro
