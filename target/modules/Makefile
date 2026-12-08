# RAM modules: make -C target/modules; upload with tools/dbg.py load build/<name>.bin
RX_PREFIX ?= $(HOME)/rx
CC := $(RX_PREFIX)/bin/rx-elf-gcc
OBJCOPY := $(RX_PREFIX)/bin/rx-elf-objcopy
NM := $(RX_PREFIX)/bin/rx-elf-nm
BUILD := build
CFLAGS := -mbig-endian-data -mcpu=rx610 -Os -ffreestanding -fno-builtin \
	-fno-pic -fno-pie -fdata-sections -ffunction-sections \
	-Wall -Wextra -Werror -std=c99
LDFLAGS := -nostdlib -Wl,-T,module.ld -Wl,--gc-sections -Wl,--no-warn-rwx-segments
MODULES := status hello chaos tetris gps txprobe hangtest aprsdry rxsnoop aprs aprstx aprsrx

# aprsrx is the only module with a per-sample hot loop, so its demodulator is
# compiled separately and can take its own optimisation level. The 4 KB
# trigger-capture buffer is opt-in: the module region is 12 KB and it was a
# third of the image.   make APRSRX_CAPTURE=1 / APRSRX_AFSK_OPT=-O2 ...
APRSRX_AFSK_OPT ?= -Os
APRSRX_DEFS ?=
ifeq ($(APRSRX_CAPTURE),1)
APRSRX_DEFS += -DAPRSRX_CAPTURE
endif

.PHONY: all clean check
all: $(MODULES:%=$(BUILD)/%.bin) $(BUILD)/baud.bin $(BUILD)/dashboard.bin $(BUILD)/ui-demo.bin $(BUILD)/update-entry.bin $(BUILD)/acars.bin $(BUILD)/acarsrx.bin

# keep the .elf: nm/map are how a module's live-pokeable data is located
.SECONDARY:

$(BUILD):
	mkdir -p $@

$(BUILD)/%.elf: %/*.c chaos/chaos.c module.ld ../platform/plat.h | $(BUILD)
	$(CC) $(CFLAGS) $(LDFLAGS) -Wl,-Map,$(BUILD)/$*.map $(wildcard $*/*.c) -o $@

$(BUILD)/aprs.elf $(BUILD)/status.elf: ../aprs_packet.h ../aprs_packet.c
$(BUILD)/debugrescue.elf: ../platform/plat_target.c ../platform/link_watch.c ../platform/link_watch.h
$(BUILD)/dashboard.elf: aprsrx/afsk.h dashboard/dashboard.c ../ui/aprs_view.c ../ui/aprs_view.h ../aprs_gps.c ../aprs_gps.h ../service/runner.h ../beacon_status.h module.ld
	$(CC) $(CFLAGS) $(LDFLAGS) -Wl,-Map,$(BUILD)/dashboard.map dashboard/dashboard.c ../ui/aprs_view.c ../aprs_gps.c -o $@
$(BUILD)/aprsnav-dashboard.o: dashboard/dashboard.c ../service/runner.h ../beacon_status.h aprsrx/afsk.h ../platform/plat.h ../aprs_gps.h ../ui/aprs_view.h | $(BUILD)
	$(CC) $(CFLAGS) -DMODULE_NO_HEADER -Dpage=dashboard_page -c $< -o $@
$(BUILD)/aprs-home-live.elf: homebadge/homebadge.c ../platform/plat.h ../service/runner.h ../beacon_status.h ../settings/runtime.h ../settings/preferences.h module.ld | $(BUILD)
	$(CC) $(CFLAGS) -DAPRS_LIVE_BADGE $(LDFLAGS) -Wl,-Map,$(BUILD)/aprs-home-live.map $< -o $@
$(BUILD)/aprsnav-badge.o: homebadge/homebadge.c ../platform/plat.h | $(BUILD)
	$(CC) $(CFLAGS) -DMODULE_NO_HEADER -Dpage=badge_page -Dtick=badge_tick -c $< -o $@
$(BUILD)/aprsnav.elf: aprsnav/aprsnav.c $(BUILD)/aprsnav-dashboard.o $(BUILD)/aprsnav-badge.o ../ui/aprs_view.c ../ui/aprs_view.h ../aprs_gps.c module.ld
	$(CC) $(CFLAGS) $(LDFLAGS) -Wl,-Map,$(BUILD)/aprsnav.map aprsnav/aprsnav.c $(BUILD)/aprsnav-dashboard.o $(BUILD)/aprsnav-badge.o ../ui/aprs_view.c ../aprs_gps.c -o $@
$(BUILD)/status.elf: ../beacon_status.h ../service/runner.h

# aprsrx: two objects so the per-sample hot file gets its own optimisation level
$(BUILD)/aprsrx.o: aprsrx/aprsrx.c aprsrx/afsk.h ../platform/plat.h module.ld | $(BUILD)
	$(CC) $(CFLAGS) $(APRSRX_DEFS) -c $< -o $@

$(BUILD)/aprsrx-afsk.o: aprsrx/afsk.c aprsrx/afsk.h module.ld | $(BUILD)
	$(CC) $(CFLAGS) $(APRSRX_DEFS) $(APRSRX_AFSK_OPT) -c $< -o $@

$(BUILD)/aprsrx.elf: $(BUILD)/aprsrx.o $(BUILD)/aprsrx-afsk.o module.ld
	$(CC) $(CFLAGS) $(LDFLAGS) -Wl,-Map,$(BUILD)/aprsrx.map $(filter %.o,$^) -o $@

$(BUILD)/%.bin: $(BUILD)/%.elf
	$(OBJCOPY) -I elf32-rx-be-ns -O binary $< $@
	@$(NM) $< | grep -E ' (_page|_header|__mod_end|_?no_fix_policy|_hangtest_[a-z_]+)$$'

# Each module's page() for 200k frames under ASan/UBSan, guard bytes around the page.
HOSTCC := cc -std=c99 -Wall -Wextra -Werror -O1 -fsanitize=address,undefined \
	-DMODULE_HOST_TEST -Wno-int-to-pointer-cast -Wno-pointer-to-int-cast

check: all
	$(MAKE) -C ../ui check
	@for m in $(MODULES); do \
	  $(HOSTCC) test_modules.c $$m/*.c -o $(BUILD)/test_$$m && echo -n "$$m: " && $(BUILD)/test_$$m || exit 1; \
	done
	@$(HOSTCC) test_gps.c gps/gps.c -o $(BUILD)/test_gps_rows && echo -n "gps rows: " && $(BUILD)/test_gps_rows
	@$(HOSTCC) test_aprstx.c -o $(BUILD)/test_aprstx_fsm && $(BUILD)/test_aprstx_fsm
	@$(HOSTCC) test_hangtest.c -o $(BUILD)/test_hangtest && $(BUILD)/test_hangtest
	@$(HOSTCC) acars/test_view.c acars/view.c ../ui/layout.c -o $(BUILD)/test_acars_view && $(BUILD)/test_acars_view
	@cc -std=c99 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -O2 -fsanitize=address,undefined test_aprsrx.c aprsrx/afsk.c -lm -o $(BUILD)/test_aprsrx && $(BUILD)/test_aprsrx

# Utility routines (header-less, at 0x1F800, run with the C command)
$(BUILD)/baud.elf: util/baud.c util.ld | $(BUILD)
	$(CC) $(CFLAGS) -nostdlib -Wl,-T,util.ld -Wl,--gc-sections -Wl,--no-warn-rwx-segments util/baud.c -o $@

$(BUILD)/baud.bin: $(BUILD)/baud.elf
	$(OBJCOPY) -I elf32-rx-be-ns -O binary $< $@

clean:
	/usr/bin/rm -rf $(BUILD)

$(BUILD)/ui-info.elf: CFLAGS += -DUI_DEMO_INFO_TITLE
$(BUILD)/ui-demo.elf $(BUILD)/ui-info.elf: ui-demo/radio.c ui-demo/demo.c ui-demo/demo.h ../ui/layout.c ../ui/layout.h ../ui/panel_layout.h ../ui/aprs_head_title.h ../platform/module_ui.h module.ld | $(BUILD)
	$(CC) $(CFLAGS) -DINTEGRATED_BUILD $(LDFLAGS) -Wl,-Map,$(@:.elf=.map) $(filter %.c,$^) -o $@

# In-radio ACARS experiment (RMOD page + tick, DTC sampler); own linker script
# pins the DTC vector words. Stop it before unload (tools/acars/inradio.py).
$(BUILD)/acarsrx.elf: acarsrx/acarsrx.c acarsrx/page.c acarsrx/acarsrx.h acarsrx/acarsrx.ld ../acars/acars.c ../acars/acars.h ../ui/layout.c ../ui/layout.h ../platform/plat.h | $(BUILD)
	$(CC) $(CFLAGS) -DINTEGRATED_BUILD -nostdlib -Wl,-T,acarsrx/acarsrx.ld -Wl,--gc-sections -Wl,--no-warn-rwx-segments -Wl,-Map,$(BUILD)/acarsrx.map acarsrx/acarsrx.c acarsrx/page.c ../acars/acars.c ../ui/layout.c -o $@

# ACARS page (RMU1): fed over the debug link by tools/acars/acars_push.py.
$(BUILD)/acars.elf: acars/radio.c acars/view.c acars/view.h ../ui/layout.c ../ui/layout.h ../ui/panel_layout.h ../platform/module_ui.h module.ld | $(BUILD)
	$(CC) $(CFLAGS) -DINTEGRATED_BUILD $(LDFLAGS) -Wl,-Map,$(BUILD)/acars.map acars/radio.c acars/view.c ../ui/layout.c -o $@

$(BUILD)/update-entry.elf: util/update-entry.c util.ld ../platform/plat.h ../service/runner.h ../beacon_status.h ../settings/runtime.h | $(BUILD)
	$(CC) $(CFLAGS) -DINTEGRATED_BUILD -nostdlib -Wl,--defsym,UTIL_ORIGIN=0x1e400 -Wl,-T,util.ld -Wl,--gc-sections -Wl,--no-warn-rwx-segments $< -o $@

$(BUILD)/update-entry.bin: $(BUILD)/update-entry.elf
	$(OBJCOPY) -I elf32-rx-be-ns -O binary $< $@
