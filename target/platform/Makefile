# Platform layer: arm point + debug channel (notes/DEBUG-CHANNEL.md).
RX_PREFIX ?= $(HOME)/rx
CC := $(RX_PREFIX)/bin/rx-elf-gcc
OBJCOPY := $(RX_PREFIX)/bin/rx-elf-objcopy
OBJDUMP := $(RX_PREFIX)/bin/rx-elf-objdump
NM := $(RX_PREFIX)/bin/rx-elf-nm
HOST_CC ?= cc

BUILD := build
CFLAGS := -mbig-endian-data -mcpu=rx610 -Os -ffreestanding -fno-builtin \
	-fno-pic -fno-pie -fdata-sections -ffunction-sections \
	-Wall -Wextra -Werror -std=c99
LDFLAGS := -nostdlib -Wl,-T,platform.ld -Wl,--gc-sections \
	-Wl,-Map,$(BUILD)/platform.map
HOST_CFLAGS := -std=c99 -Wall -Wextra -Werror -O1 -fsanitize=address,undefined

.PHONY: all check host-check clean

all: $(BUILD)/platform.bin $(BUILD)/platform.syms

$(BUILD):
	mkdir -p $@

$(BUILD)/%.o: %.c plat.h link_watch.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(BUILD)/plat_asm.o: plat_asm.S | $(BUILD)
	$(CC) $(CPPFLAGS) -mbig-endian-data -mcpu=rx610 -Wa,--fatal-warnings -c $< -o $@

$(BUILD)/platform.elf: $(BUILD)/plat_asm.o $(BUILD)/dbg_core.o $(BUILD)/overlay.o $(BUILD)/link_watch.o $(BUILD)/plat_target.o platform.ld
	$(CC) $(CFLAGS) $(LDFLAGS) $(filter %.o,$^) -o $@

$(BUILD)/platform.bin: $(BUILD)/platform.elf
	$(OBJCOPY) -I elf32-rx-be-ns -O binary $< $@

$(BUILD)/platform.syms: $(BUILD)/platform.elf
	$(NM) $< | sort > $@

$(BUILD)/test_dbg_core: dbg_core.c test_dbg_core.c plat.h | $(BUILD)
	$(HOST_CC) $(HOST_CFLAGS) dbg_core.c test_dbg_core.c -o $@

$(BUILD)/test_overlay: overlay.c test_overlay.c plat.h | $(BUILD)
	$(HOST_CC) $(HOST_CFLAGS) overlay.c test_overlay.c -o $@

$(BUILD)/test_link_watch: link_watch.c link_watch.h test_link_watch.c | $(BUILD)
	$(HOST_CC) $(HOST_CFLAGS) link_watch.c test_link_watch.c -o $@

host-check: $(BUILD)/test_dbg_core $(BUILD)/test_overlay $(BUILD)/test_link_watch
	$(BUILD)/test_dbg_core
	$(BUILD)/test_overlay
	$(BUILD)/test_link_watch

check: all host-check
	python3 -I ../../tools/target/verify_platform.py --elf $(BUILD)/platform.elf \
		--binary $(BUILD)/platform.bin --objdump $(OBJDUMP) --nm $(NM) $(VERIFY_FLAGS)

clean:
	/usr/bin/rm -rf $(BUILD)
