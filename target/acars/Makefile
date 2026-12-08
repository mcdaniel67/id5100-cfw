# ACARS receiver: host tests and the laptop decoder. make -C target/acars check
ROOT := ../..
BUILD ?= $(ROOT)/work/acars
CC ?= cc
CFLAGS := -std=c99 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -O2 -g -fsanitize=address,undefined
RXCC := $(HOME)/rx/bin/rx-elf-gcc

.PHONY: check host-check tool target-check
check: host-check
$(BUILD):
	mkdir -p $@
$(BUILD)/test_acars: test_acars.c acars.c acars.h | $(BUILD)
	$(CC) $(CFLAGS) test_acars.c acars.c -lm -o $@
$(BUILD)/acars_host: acars_host.c acars.c acars.h | $(BUILD)
	$(CC) -std=c99 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -O2 acars_host.c acars.c -lm -o $@
$(BUILD)/test_acars_view: ../modules/acars/test_view.c ../modules/acars/view.c ../modules/acars/view.h ../ui/layout.c | $(BUILD)
	$(CC) $(CFLAGS) -DMODULE_HOST_TEST -Wno-int-to-pointer-cast -Wno-pointer-to-int-cast ../modules/acars/test_view.c ../modules/acars/view.c ../ui/layout.c -o $@
$(BUILD)/test_acarsrx: ../modules/acarsrx/test_acarsrx.c ../modules/acarsrx/acarsrx.c ../modules/acarsrx/page.c ../modules/acarsrx/acarsrx.h test_acars.c acars.c acars.h ../ui/layout.c | $(BUILD)
	$(CC) $(CFLAGS) -DACARSRX_HOST_TEST -DMODULE_HOST_TEST -Wno-int-to-pointer-cast -Wno-pointer-to-int-cast -I. ../modules/acarsrx/test_acarsrx.c acars.c ../ui/layout.c -lm -o $@
host-check: $(BUILD)/test_acars $(BUILD)/acars_host $(BUILD)/test_acars_view $(BUILD)/test_acarsrx
	$(BUILD)/test_acars
	$(BUILD)/test_acars_view
	$(BUILD)/test_acarsrx
tool: $(BUILD)/acars_host
# Proves the decoder builds freestanding for MAIN (not linked into any image yet).
target-check: | $(BUILD)
	$(RXCC) -mbig-endian-data -mcpu=rx610 -Os -ffreestanding -fno-builtin -Wall -Wextra -Werror -std=c99 -c acars.c -o $(BUILD)/acars-rx.o
