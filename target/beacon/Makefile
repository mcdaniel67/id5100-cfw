RX_PREFIX ?= $(HOME)/rx
CC := $(RX_PREFIX)/bin/rx-elf-gcc
OBJCOPY := $(RX_PREFIX)/bin/rx-elf-objcopy
NM := $(RX_PREFIX)/bin/rx-elf-nm
BUILD ?= build
CFLAGS := -mbig-endian-data -mcpu=rx610 -Os -ffreestanding -fno-builtin \
 -fno-pic -fno-pie -fdata-sections -ffunction-sections -Wall -Wextra -Werror \
 $(EXTRA_CPPFLAGS) -std=c99 -DBEACON_BUILD -DAPRS_STATE_ADDRESS=0x1c400u
.PHONY: all check
# The scheduler-site hook is opt-in: it hung 1.33 and is unproven (notes/APRS-SERVICE.md).
HOOK := $(if $(findstring -DBEACON_SCHED_HOOK,$(EXTRA_CPPFLAGS)),$(BUILD)/scheduler_hook.bin)
all: $(BUILD)/beacon.bin $(BUILD)/beacon.syms $(HOOK)
$(BUILD):
	mkdir -p $@
$(BUILD)/entry.o: entry.S | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@
$(BUILD)/status_blob.o: status_blob.S ../../target/modules/build/status.bin | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@
$(BUILD)/%.o: ../%.c ../aprs_fixed.h ../generated/fixed_beacon.h packet_slot.h ../aprs_packet.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@
$(BUILD)/beacon.elf: $(BUILD)/entry.o $(BUILD)/status_blob.o $(BUILD)/rx_target.o \
	 $(BUILD)/aprs_fixed.o $(BUILD)/aprs_packet.o $(BUILD)/beacon_run.o beacon.ld
	$(CC) $(CFLAGS) -nostdlib -Wl,-T,beacon.ld -Wl,--gc-sections \
	 -Wl,-Map,$(BUILD)/beacon.map $(filter %.o,$^) -o $@
$(BUILD)/beacon.bin: $(BUILD)/beacon.elf
	$(OBJCOPY) -I elf32-rx-be-ns -O binary $< $@
$(BUILD)/scheduler_hook.bin: $(BUILD)/beacon.elf ../../tools/target/build_scheduler_hook.py
	python3 ../../tools/target/build_scheduler_hook.py --elf $< --output $@ \
	 --prefix $(RX_PREFIX)/bin/rx-elf --symbol _beacon_run_entry

$(BUILD)/beacon.syms: $(BUILD)/beacon.elf
	$(NM) -n $< > $@
$(BUILD)/test_beacon: test_beacon.c ../rx_target.c ../aprs_fixed.c ../aprs_fixed.h ../aprs_packet.c | $(BUILD)
	cc -std=c99 -Wall -Wextra -Werror -Wno-int-to-pointer-cast -O1 \
	 $(EXTRA_CPPFLAGS) -DBEACON_BUILD -DBEACON_HOST_TEST -DAPRS_STATE_ADDRESS=0x1c400u \
	 test_beacon.c ../aprs_fixed.c ../aprs_packet.c -o $@
check: all $(BUILD)/test_beacon
	$(BUILD)/test_beacon
	python3 ../../tools/target/verify_beacon.py --build $(BUILD) $(VERIFY_FLAGS)
