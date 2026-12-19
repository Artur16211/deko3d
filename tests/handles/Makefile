# tests/handles: handles.nro, which checks on the GPU that a shader can combine an image handle and a sampler handle
# at run time (dkMakeImageHandle | dkMakeSamplerHandle, read as a bindless sampler: GL_ARB_bindless_texture), so one
# image is sampled through either of two samplers. Linked against this tree's lib/libdeko3dd.a (build the library
# first); the compute shader is compiled with devkitPro's uam. It prints one line a check, then a summary, with
# svcOutputDebugString, to stdout and to sdmc:/switch/deko3d_test/<name of the NRO>.txt, and returns 1 when a check
# failed. Run it on the console.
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
all: handles.nro

$(BUILD)/handles.dksh: source/handles.comp
	@mkdir -p $(BUILD)
	$(UAM) -s comp -o $@ $<

$(BUILD)/handles_dksh.o $(BUILD)/handles_dksh.h: $(BUILD)/handles.dksh
	cd $(BUILD) && bin2s -a 256 -H handles_dksh.h handles.dksh > handles_dksh.s && $(CC) $(ARCH) -c handles_dksh.s -o handles_dksh.o

$(BUILD)/main.o: source/main.c $(BUILD)/handles_dksh.h $(TOP)/include/deko3d.h
	$(CC) $(CFLAGS) -c $< -o $@

handles.elf: $(BUILD)/main.o $(BUILD)/handles_dksh.o $(TOP)/lib/libdeko3dd.a
	$(CC) $(LDFLAGS) $(BUILD)/main.o $(BUILD)/handles_dksh.o $(LIBS) -o $@

handles.nacp:
	nacptool --create "handles" "deko3d" "1.0.0" $@

handles.nro: handles.elf handles.nacp
	elf2nro $< $@ --nacp=handles.nacp

clean:
	rm -rf $(BUILD) handles.elf handles.nacp handles.nro
