RX_PREFIX ?= $(HOME)/opt/rx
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

.PHONY: clean check host-check generate

# The standalone fixed-beacon image is gone; the integrated service in
# service/ links aprs_fixed.c and rx_target.c. This Makefile keeps host tests
# and the generated fixed-frame header those files still read.
generate:
	python3 ../tools/target/gen_fixed_beacon.py

$(BUILD):
	mkdir -p $@

$(BUILD)/test_g3ruh_baseband: g3ruh_baseband.c g3ruh_baseband.h aprs_packet.c aprs_packet.h test_g3ruh_baseband.c | $(BUILD)
	$(HOST_CC) $(HOST_CFLAGS) g3ruh_baseband.c aprs_packet.c test_g3ruh_baseband.c -o $@

$(BUILD)/test_phone_frame: phone_frame.c phone_frame.h link_msg.h aprs_packet.c aprs_packet.h test_ui_frame.h test_phone_frame.c | $(BUILD)
	$(HOST_CC) $(HOST_CFLAGS) aprs_packet.c phone_frame.c test_phone_frame.c -o $@

$(BUILD)/test_radio_set: radio_set.c radio_set.h link_companion.h test_radio_set.c | $(BUILD)
	$(HOST_CC) $(HOST_CFLAGS) test_radio_set.c -o $@

host-check: $(BUILD)/test_g3ruh_baseband $(BUILD)/test_phone_frame $(BUILD)/test_radio_set
	$(BUILD)/test_radio_set
	$(BUILD)/test_g3ruh_baseband
	$(BUILD)/test_phone_frame

check: host-check
	python3 ../tools/target/gen_fixed_beacon.py --check

clean:
	/usr/bin/rm -rf $(BUILD)
