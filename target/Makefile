RX_PREFIX ?= $(HOME)/rx
CC := $(RX_PREFIX)/bin/rx-elf-gcc
OBJCOPY := $(RX_PREFIX)/bin/rx-elf-objcopy
READELF := $(RX_PREFIX)/bin/rx-elf-readelf
OBJDUMP := $(RX_PREFIX)/bin/rx-elf-objdump
HOST_CC ?= cc

BUILD := build
CFLAGS := -mbig-endian-data -mcpu=rx610 -Os -ffreestanding -fno-builtin \
	-fno-pic -fno-pie -fdata-sections -ffunction-sections \
	-Wall -Wextra -Werror -std=c99
HOST_CFLAGS := -std=c99 -Wall -Wextra -Werror -I.
LDFLAGS := -nostdlib -Wl,-T,linker.ld -Wl,--gc-sections \
	-Wl,-Map,$(BUILD)/aprs_fixed.map

.PHONY: all clean check host-check generate

all: $(BUILD)/aprs_fixed.bin

generate:
	python3 ../tools/target/gen_fixed_beacon.py

$(BUILD):
	mkdir -p $@

$(BUILD)/%.o: %.c aprs_fixed.h generated/fixed_beacon.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/scheduler_entry.o: scheduler_entry.S | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/aprs_fixed.elf: $(BUILD)/aprs_fixed.o $(BUILD)/rx_target.o \
		$(BUILD)/scheduler_entry.o linker.ld
	$(CC) $(CFLAGS) $(LDFLAGS) $(filter %.o,$^) -o $@

$(BUILD)/aprs_fixed.bin: $(BUILD)/aprs_fixed.elf
	$(OBJCOPY) -I elf32-rx-be-ns -O binary $< $@

$(BUILD)/scheduler_hook.bin: $(BUILD)/aprs_fixed.elf \
		../tools/target/build_scheduler_hook.py
	python3 ../tools/target/build_scheduler_hook.py --elf $< --output $@ \
		--prefix $(RX_PREFIX)/bin/rx-elf

# The lifecycle core is host-only until a safe periodic/main-loop entry point
# and a verified RAM slot for its 48-byte state are settled.  Flash capacity
# (cave A: 188,928 bytes) is not the blocker; entering the code without those
# contracts would be speculative.
$(BUILD)/test_aprs_lifecycle: aprs_lifecycle.c test_aprs_lifecycle.c \
		aprs_lifecycle.h aprs_fixed.h | $(BUILD)
	$(HOST_CC) $(HOST_CFLAGS) aprs_lifecycle.c test_aprs_lifecycle.c -o $@

host-check: $(BUILD)/test_aprs_lifecycle
	$(BUILD)/test_aprs_lifecycle

check: $(BUILD)/aprs_fixed.bin $(BUILD)/scheduler_hook.bin host-check
	python3 ../tools/target/verify_aprs_elf.py --elf $(BUILD)/aprs_fixed.elf \
		--binary $(BUILD)/aprs_fixed.bin --readelf $(READELF) \
		--objdump $(OBJDUMP)
	python3 ../tools/target/gen_fixed_beacon.py --check

clean:
	/usr/bin/rm -rf $(BUILD)
