RX_PREFIX ?= $(HOME)/opt/rx
CC := $(RX_PREFIX)/bin/rx-elf-gcc
OBJCOPY := $(RX_PREFIX)/bin/rx-elf-objcopy
NM := $(RX_PREFIX)/bin/rx-elf-nm
BUILD := ../../work/integrated-build
FLAGS := -mbig-endian-data -mcpu=rx610 -Os -ffreestanding -fno-builtin -fno-pic -fno-pie -fdata-sections -ffunction-sections -Wall -Wextra -Werror -std=c99 -DBEACON_BUILD -DBEACON_AUTO -DBEACON_DYNAMIC -DBEACON_TIMED -DINTEGRATED_BUILD -DAPRS_STATE_ADDRESS=0x1c400u -MMD -MP $(EXTRA_CPPFLAGS)
OBJS := entry build_id integrated service clock beacon_run rx_target aprs_fixed aprs_packet aprs_gps receiver afsk status ui_target ui_controls ui_badge ui_view ui_dashboard ui_editor ui_geo ui_adl preferences settings_runtime journal dataflash
# Phone APRS messaging is opt-in (EXTRA_CPPFLAGS=-DLINK_MSG); standalone CFW leaves it out.
ifneq ($(findstring -DLINK_MSG,$(EXTRA_CPPFLAGS)),)
OBJS += aprs_message
endif
# MENU > Modchip (EXTRA_CPPFLAGS=-DMODCHIP_MENU): its own top-MENU page; needs the head panel.
ifneq ($(filter -DMODCHIP_MENU,$(EXTRA_CPPFLAGS)),)
ifeq ($(filter -DAPRS_HEAD_PANEL,$(EXTRA_CPPFLAGS)),)
$(error MODCHIP_MENU requires APRS_HEAD_PANEL)
endif
OBJS += ui_modchip
endif
ifneq ($(filter -DLINK_AUTOLOAD,$(EXTRA_CPPFLAGS)),)
ifeq ($(filter -DLINK_MSG,$(EXTRA_CPPFLAGS)),)
$(error LINK_AUTOLOAD requires LINK_MSG)
endif
LINK_DIR := $(abspath $(BUILD))/autoload
$(BUILD)/integrated.o: FLAGS += -I$(BUILD)
$(BUILD)/integrated.o: $(BUILD)/link_image.inc
.PHONY: force_link
$(BUILD)/link_image.inc: force_link | $(BUILD)
	$(MAKE) -C ../modules BUILD=$(LINK_DIR) $(LINK_DIR)/link4.bin
	python3 ../../tools/target/embed_link.py $(NM) $(LINK_DIR)/link4.bin $@
endif
-include $(OBJS:%=$(BUILD)/%.d)
$(OBJS:%=$(BUILD)/%.o): firmware.mk
.PHONY: all
.DEFAULT_GOAL := all
all: $(BUILD)/integrated.bin $(BUILD)/integrated.syms
$(BUILD):
	mkdir -p $@
$(BUILD)/%.o: %.c *.h ../platform/plat.h | $(BUILD)
	$(CC) $(FLAGS) -c $< -o $@
$(BUILD)/entry.o: entry.S | $(BUILD)
	$(CC) $(FLAGS) -c $< -o $@
$(BUILD)/build_id.o: build_id.c ../build_id.h | $(BUILD)
	$(CC) $(FLAGS) $(if $(CFW_RELEASE),'-DCFW_RELEASE="$(CFW_RELEASE)"') $(if $(CFW_COMMIT),'-DCFW_COMMIT="$(CFW_COMMIT)"') -c $< -o $@
$(BUILD)/integrated.o: ../ui/aprs_target.h ../ui/aprs_controls.h
$(BUILD)/dataflash.o: ../settings/dataflash.c ../settings/runtime.h | $(BUILD)
	$(CC) $(FLAGS) -c $< -o $@
$(BUILD)/preferences.o: ../settings/preferences.c ../settings/preferences.h | $(BUILD)
	$(CC) $(FLAGS) -c $< -o $@
$(BUILD)/settings_runtime.o: ../settings/runtime.c ../settings/runtime.h | $(BUILD)
	$(CC) $(FLAGS) -c $< -o $@
$(BUILD)/journal.o: ../settings/journal.c ../settings/journal.h | $(BUILD)
	$(CC) $(FLAGS) -c $< -o $@
$(BUILD)/ui_geo.o: ../ui/aprs_geo.c ../ui/aprs_geo.h | $(BUILD)
	$(CC) $(FLAGS) -c $< -o $@
$(BUILD)/ui_editor.o: ../ui/aprs_editor.c ../ui/aprs_editor.h | $(BUILD)
	$(CC) $(FLAGS) -c $< -o $@
$(BUILD)/ui_adl.o: ../ui/aprs_adl_build.c ../ui/aprs_adl_build.h ../ui/aprs_adl.h ../ui/panel_layout.h | $(BUILD)
	$(CC) $(FLAGS) -c $< -o $@
$(BUILD)/ui_view.o: ../ui/aprs_view.c ../ui/aprs_view.h runner.h | $(BUILD)
	$(CC) $(FLAGS) -c $< -o $@
$(BUILD)/ui_dashboard.o: ../modules/dashboard/dashboard.c ../ui/aprs_view.h ../modules/aprsrx/afsk.h runner.h | $(BUILD)
	$(CC) $(FLAGS) -DMODULE_NO_HEADER -Dpage=integrated_dashboard_page -c $< -o $@
$(BUILD)/ui_target.o: ../ui/aprs_target.c ../ui/aprs_target.h ../ui/aprs_controls.h ../ui/aprs_adl_build.h ../ui/aprs_adl.h ../ui/modchip.h ../ui/menu_slots.h ../link_companion.h ../build_id.h | $(BUILD)
	$(CC) $(FLAGS) -c $< -o $@
$(BUILD)/ui_modchip.o: ../ui/modchip.c ../ui/modchip.h | $(BUILD)
	$(CC) $(FLAGS) -c $< -o $@
$(BUILD)/ui_controls.o: ../ui/aprs_controls.c ../ui/aprs_controls.h | $(BUILD)
	$(CC) $(FLAGS) -c $< -o $@
$(BUILD)/ui_badge.o: ../modules/homebadge/homebadge.c ../platform/plat.h | $(BUILD)
	$(CC) $(FLAGS) -DMODULE_NO_HEADER -Dpage=aprs_ui_badge_page -Dtick=aprs_ui_badge_tick -c $< -o $@
$(BUILD)/%.o: ../%.c ../*.h ../platform/plat.h | $(BUILD)
	$(CC) $(FLAGS) -c $< -o $@
$(BUILD)/receiver.o: ../modules/aprsrx/aprsrx.c ../modules/aprsrx/afsk.h ../platform/plat.h | $(BUILD)
	$(CC) $(FLAGS) -Dpage=integrated_rx_page -Dtick=integrated_rx_tick -Dheader=integrated_rx_header -c $< -o $@
$(BUILD)/afsk.o: ../modules/aprsrx/afsk.c ../modules/aprsrx/afsk.h | $(BUILD)
	$(CC) $(FLAGS) -O2 -c $< -o $@
$(BUILD)/status.o: ../modules/status/status.c ../modules/status/packet.c ../*.h *.h ../platform/plat.h | $(BUILD)
	$(CC) $(FLAGS) -Dpage=integrated_status_page -Dheader=integrated_status_header -c $< -o $@
$(BUILD)/integrated.elf: $(OBJS:%=$(BUILD)/%.o) integrated.ld
	$(CC) $(FLAGS) -nostdlib -Wl,-T,integrated.ld -Wl,--gc-sections -Wl,-Map,$(BUILD)/integrated.map $(filter %.o,$^) -o $@
$(BUILD)/integrated.bin: $(BUILD)/integrated.elf
	$(OBJCOPY) -I elf32-rx-be-ns -O binary $< $@
$(BUILD)/integrated.syms: $(BUILD)/integrated.elf
	$(NM) -n $< > $@
