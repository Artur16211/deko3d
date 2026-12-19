# tests/transfer: transfer.nro, which runs deko3d's CPU texel access, image clears and buffer fills on the GPU and
# checks the bytes against each other (CPU tiling against the copy engine's), linked against this tree's
# lib/libdeko3dd.a (build the library first). It prints one line a check, then a summary, with
# svcOutputDebugString, to stdout and to sdmc:/switch/deko3d_test/<name of the NRO>.txt, and returns 1 when a check failed. Run it on the console.
ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO in your environment. export DEVKITPRO=<path to>/devkitpro")
endif
include $(DEVKITPRO)/libnx/switch_rules

TOP     := $(abspath $(CURDIR)/../..)
BUILD   := build
ARCH    := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
CFLAGS  := $(ARCH) -g -O2 -Wall -Wextra -Werror -std=gnu11 -D__SWITCH__ -I$(TOP)/include -I$(LIBNX)/include
LDFLAGS := $(ARCH) -specs=$(LIBNX)/switch.specs -g
LIBS    := -L$(TOP)/lib -ldeko3dd -L$(LIBNX)/lib -lnx -lm

CFILES  := $(sort $(wildcard source/*.c))
OFILES  := $(patsubst source/%.c,$(BUILD)/%.o,$(CFILES))

.PHONY: all clean
all: transfer.nro

$(BUILD)/%.o: source/%.c $(TOP)/include/deko3d.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

transfer.elf: $(OFILES) $(TOP)/lib/libdeko3dd.a
	$(CC) $(LDFLAGS) $(OFILES) $(LIBS) -o $@

transfer.nacp:
	nacptool --create "transfer" "deko3d" "1.0.0" $@

transfer.nro: transfer.elf transfer.nacp
	elf2nro $< $@ --nacp=transfer.nacp

clean:
	rm -rf $(BUILD) transfer.elf transfer.nacp transfer.nro
