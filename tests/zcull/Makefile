# tests/zcull: zcull.nro, which checks dkCmdBufSaveZcull and dkCmdBufRestoreZcull on the GPU: Zcull data saved from one
# depth target and restored after another was bound must leave depth testing exact (an occluded draw passes no samples,
# one in front passes all), and the Zcull counters with the data restored are printed next to those without. Linked
# against this tree's lib/libdeko3dd.a (build the library first); the shaders are compiled with devkitPro's uam. It
# prints one line a check, then a summary, with svcOutputDebugString, to stdout and to
# sdmc:/switch/deko3d_test/<name of the NRO>.txt, and returns 1 when a check failed. Run it on the console.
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

.PHONY: all clean
all: zcull.nro

$(BUILD)/%.dksh: source/%
	@mkdir -p $(BUILD)
	$(UAM) -s $(if $(filter %.vert,$<),vert,frag) -o $@ $<

$(BUILD)/shaders.o $(BUILD)/shaders.h: $(BUILD)/quad.vert.dksh $(BUILD)/empty.frag.dksh
	cd $(BUILD) && bin2s -a 256 -H shaders.h quad.vert.dksh empty.frag.dksh > shaders.s && $(CC) $(ARCH) -c shaders.s -o shaders.o

$(BUILD)/main.o: source/main.c $(BUILD)/shaders.h $(TOP)/include/deko3d.h
	$(CC) $(CFLAGS) -c $< -o $@

zcull.elf: $(BUILD)/main.o $(BUILD)/shaders.o $(TOP)/lib/libdeko3dd.a
	$(CC) $(LDFLAGS) $(BUILD)/main.o $(BUILD)/shaders.o $(LIBS) -o $@

zcull.nacp:
	nacptool --create "zcull" "deko3d" "1.0.0" $@

zcull.nro: zcull.elf zcull.nacp
	elf2nro $< $@ --nacp=zcull.nacp

clean:
	rm -rf $(BUILD) zcull.elf zcull.nacp zcull.nro
