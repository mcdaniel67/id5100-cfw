# RAM modules: make -C target/modules; upload with tools/dbg.py load build/<name>.bin
RX_PREFIX ?= $(HOME)/opt/rx
CC := $(RX_PREFIX)/bin/rx-elf-gcc
OBJCOPY := $(RX_PREFIX)/bin/rx-elf-objcopy
NM := $(RX_PREFIX)/bin/rx-elf-nm
BUILD := build
CFLAGS := -mbig-endian-data -mcpu=rx610 -Os -ffreestanding -fno-builtin \
	-fno-pic -fno-pie -fdata-sections -ffunction-sections \
	-Wall -Wextra -Werror -std=c99
comma := ,
LDFLAGS := -nostdlib -Wl,-T,module.ld -Wl,--gc-sections -Wl,--no-warn-rwx-segments
MODULES := status hangtest aprsrx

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
all: $(MODULES:%=$(BUILD)/%.bin) $(BUILD)/baud.bin $(BUILD)/dashboard.bin $(BUILD)/ui-demo.bin $(BUILD)/update-entry.bin $(BUILD)/link4.bin $(BUILD)/fbtest.bin

# keep the .elf: nm/map are how a module's live-pokeable data is located
.SECONDARY:

$(BUILD):
	mkdir -p $@

$(BUILD)/%.elf: %/*.c module.ld ../platform/plat.h | $(BUILD)
	$(CC) $(CFLAGS) $(LDFLAGS) -Wl,-Map,$(BUILD)/$*.map $(wildcard $*/*.c) -o $@

$(BUILD)/status.elf: ../aprs_packet.h ../aprs_packet.c
$(BUILD)/dashboard.elf: aprsrx/afsk.h dashboard/dashboard.c ../ui/aprs_view.c ../ui/aprs_view.h ../aprs_gps.c ../aprs_gps.h ../service/runner.h ../beacon_status.h module.ld
	$(CC) $(CFLAGS) $(LDFLAGS) -Wl,-Map,$(BUILD)/dashboard.map dashboard/dashboard.c ../ui/aprs_view.c ../aprs_gps.c -o $@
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
	@$(HOSTCC) test_hangtest.c -o $(BUILD)/test_hangtest && $(BUILD)/test_hangtest
	@$(HOSTCC) -DMODULE_HOST_TEST fbtest/test_fbtest.c fbtest/fbtest.c ../ui/fbz.c -o $(BUILD)/test_fbtest && $(BUILD)/test_fbtest
	@cc -std=c99 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -O2 -fsanitize=address,undefined test_aprsrx.c aprsrx/afsk.c -lm -o $(BUILD)/test_aprsrx && $(BUILD)/test_aprsrx

# Utility routines (header-less, at 0x1F800, run with the C command)
$(BUILD)/baud.elf: util/baud.c util.ld | $(BUILD)
	$(CC) $(CFLAGS) -nostdlib -Wl,-T,util.ld -Wl,--gc-sections -Wl,--no-warn-rwx-segments util/baud.c -o $@

$(BUILD)/baud.bin: $(BUILD)/baud.elf
	$(OBJCOPY) -I elf32-rx-be-ns -O binary $< $@

clean:
	/usr/bin/rm -rf $(BUILD)

# Text-page UI toolkit demo (target/ui/layout.c); host preview: make -C ../ui preview
$(BUILD)/ui-demo.elf: ui-demo/radio.c ui-demo/demo.c ui-demo/demo.h ../ui/layout.c ../ui/layout.h ../ui/panel_layout.h ../ui/aprs_head_title.h ../platform/module_ui.h module.ld | $(BUILD)
	$(CC) $(CFLAGS) -DINTEGRATED_BUILD $(LDFLAGS) -Wl,-Map,$(@:.elf=.map) $(filter %.c,$^) -o $@

$(BUILD)/update-entry.elf: util/update-entry.c util.ld ../platform/plat.h ../service/runner.h ../beacon_status.h ../settings/runtime.h | $(BUILD)
	$(CC) $(CFLAGS) -DINTEGRATED_BUILD -nostdlib -Wl,--defsym,UTIL_ORIGIN=0x1e400 -Wl,-T,util.ld -Wl,--gc-sections -Wl,--no-warn-rwx-segments $< -o $@

$(BUILD)/update-entry.bin: $(BUILD)/update-entry.elf
	$(OBJCOPY) -I elf32-rx-be-ns -O binary $< $@
	@# Budget 0x1E400..0x1E5FF: the link message box starts at 0x1E700 (target/link_msg.h).
	@test $$(stat -c%s $@) -le 512 || { echo "update-entry.bin exceeds its 512-byte budget below the link message box" >&2; exit 1; }

# link4 (rx7): the companion link, embedded by --link-autoload (notes/LINK.md "link4").
$(BUILD)/link4.elf: link0/link0.c link4.ld ../platform/plat.h aprsrx/afsk.h ../link_msg.h ../link_companion.h ../aprs_packet.h ../../hardware/xiao-kiss/main/frames.h | $(BUILD)
	$(CC) $(CFLAGS) -DLINK_DUPLEX -DLINK_MSG -DLINK_INPUT -DLINK_FAST -DLINK_COMPANION -DPARSER_MAX=128 $(filter-out -Wl$(comma)-T$(comma)module.ld,$(LDFLAGS)) -Wl,-T,link4.ld -Wl,-e,_tick -Wl,-Map,$(BUILD)/link4.map $< -o $@

# These two pieces are paired by the MAIN builder. Never upload the RAM half alone.
$(BUILD)/launcher.elf: link0/link0.c launcher.ld applink/display.h ../../hardware/xiao-kiss/main/app_link.h ../platform/plat.h aprsrx/afsk.h ../link_msg.h ../link_companion.h ../aprs_packet.h ../../hardware/xiao-kiss/main/frames.h | $(BUILD)
	$(CC) $(CFLAGS) -DLINK_DUPLEX -DLINK_MSG -DLINK_INPUT -DLINK_FAST -DLINK_COMPANION -DLINK_APPS -DPARSER_MAX=138 $(filter-out -Wl$(comma)-T$(comma)module.ld,$(LDFLAGS)) -Wl,-T,launcher.ld -Wl,-e,_tick -Wl,-Map,$(BUILD)/launcher.map $< -o $@
$(BUILD)/launcher.bin: $(BUILD)/launcher.elf
	$(OBJCOPY) -I elf32-rx-be-ns -O binary -R .panel -R .constants $< $@
	$(OBJCOPY) -I elf32-rx-be-ns -O binary -j .panel -j .constants $< $(BUILD)/launcher.rom
	python3 -c 'import hashlib,pathlib; p=pathlib.Path("$@"); b=p.read_bytes(); assert b[16:20]==b"LROM"; p.write_bytes(b[:20]+hashlib.sha256(p.with_suffix(".rom").read_bytes()).digest()+b[52:])'


# Head framebuffer-mode bench test (needs head 1.29): streams a moving frame ~30 s.
$(BUILD)/fbtest.elf: fbtest/fbtest.c fbtest/fbtest.h ../ui/fbz.c ../ui/fbz.h ../platform/plat.h module.ld | $(BUILD)
	$(CC) $(CFLAGS) $(LDFLAGS) -Wl,-Map,$(BUILD)/fbtest.map fbtest/fbtest.c ../ui/fbz.c -o $@

# Optional RAM-only FBZ peer. Keep the stock link4 build unchanged.
$(BUILD)/applink.elf: link0/link0.c applink/display.h module.ld ../platform/plat.h aprsrx/afsk.h ../ui/fbz.h ../service/runner.h ../beacon_status.h ../ui/aprs_target.h $(addprefix ../../hardware/xiao-kiss/main/,app_link.h apps.h frames.h) | $(BUILD)
	$(CC) $(CFLAGS) -DLINK_DUPLEX -DLINK_APPS -DPARSER_MAX=138 $(LDFLAGS) -Wl,-e,_tick -Wl,-Map,$(BUILD)/applink.map $< -o $@
	@test $$(printf '%d' 0x$$($(NM) $@ | awk '/ __mod_end$$/{print $$1}')) -le $$((0x1e000))
