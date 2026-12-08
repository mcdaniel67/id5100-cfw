# Recovery guard (notes/BOOT-BLOCK.md). Kept apart from ../Makefile so the
# APRS target lane and the guard build and change independently.
RX_PREFIX ?= $(HOME)/rx
CC := $(RX_PREFIX)/bin/rx-elf-gcc
OBJCOPY := $(RX_PREFIX)/bin/rx-elf-objcopy
OBJDUMP := $(RX_PREFIX)/bin/rx-elf-objdump

BUILD := build
ASFLAGS := -mbig-endian-data -mcpu=rx610 -Wa,--fatal-warnings
LDFLAGS := -nostdlib -Wl,-T,recovery_guard.ld -Wl,-Map,$(BUILD)/recovery_guard.map

.PHONY: all check clean

all: $(BUILD)/recovery_guard.bin

$(BUILD):
	mkdir -p $@

$(BUILD)/recovery_guard.elf: recovery_guard.S recovery_guard.ld | $(BUILD)
	$(CC) $(ASFLAGS) $(LDFLAGS) recovery_guard.S -o $@

$(BUILD)/recovery_guard.bin: $(BUILD)/recovery_guard.elf
	$(OBJCOPY) -I elf32-rx-be-ns -O binary $< $@

check: $(BUILD)/recovery_guard.bin
	python3 -I ../../tools/target/verify_guard.py --binary $< --objdump $(OBJDUMP)

clean:
	/usr/bin/rm -rf $(BUILD)
