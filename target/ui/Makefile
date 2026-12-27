BUILD ?= ../../work/ui-check
HOSTCC ?= cc
CFLAGS := -std=c99 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined
.PHONY: check
$(BUILD):
	mkdir -p $@
$(BUILD)/test_aprs_view: aprs_view.c aprs_view.h test_aprs_view.c ../service/runner.h ../beacon_status.h | $(BUILD)
	$(HOSTCC) $(CFLAGS) aprs_view.c test_aprs_view.c -o $@
$(BUILD)/test_dashboard: ../service/runner.h ../beacon_status.h test_dashboard.c ../modules/dashboard/dashboard.c aprs_view.c aprs_view.h ../aprs_gps.c ../aprs_gps.h ../modules/aprsrx/afsk.h | $(BUILD)
	$(HOSTCC) $(CFLAGS) -DMODULE_HOST_TEST test_dashboard.c aprs_view.c ../aprs_gps.c -o $@
$(BUILD)/test_uiprobe: test_uiprobe.c ../modules/uiprobe/uiprobe.c | $(BUILD)
	$(HOSTCC) $(CFLAGS) -DMODULE_HOST_TEST test_uiprobe.c -o $@
$(BUILD)/test_homebadge: test_homebadge.c ../modules/homebadge/homebadge.c | $(BUILD)
	$(HOSTCC) $(CFLAGS) -DMODULE_HOST_TEST test_homebadge.c -o $@
$(BUILD)/test_aprs_controls: test_aprs_controls.c aprs_controls.c aprs_controls.h | $(BUILD)
	$(HOSTCC) $(CFLAGS) test_aprs_controls.c aprs_controls.c -o $@
$(BUILD)/test_aprs_target: ../service/runner.h ../beacon_status.h test_aprs_target.c test_stock_model.h aprs_target.c aprs_target.h ../aprs_gps.c ../aprs_gps.h aprs_controls.c aprs_controls.h aprs_editor.c aprs_editor.h aprs_geo.c aprs_geo.h ../settings/runtime.c ../settings/preferences.c | $(BUILD)
	$(HOSTCC) $(CFLAGS) -DAPRS_UI_HOST_TEST test_aprs_target.c aprs_controls.c aprs_editor.c aprs_geo.c aprs_view.c aprs_adl_build.c ../aprs_gps.c ../settings/runtime.c ../settings/preferences.c ../aprs_packet.c -o $@
$(BUILD)/test_aprs_target: channel_tune.h ../aprs_channel.h drive_state.h radio_data.h radio_pages.h aprs_head_title.h panel_layout.h aprs_view.c aprs_view.h aprs_adl.h aprs_adl_build.c aprs_adl_build.h
$(BUILD)/test_aprs_target_modchip: $(BUILD)/test_aprs_target test_stock_model.h modchip.c modchip.h menu_slots.h ../link_companion.h ../link_msg.h
	$(HOSTCC) $(CFLAGS) -DAPRS_UI_HOST_TEST -DCOMPANION test_aprs_target.c aprs_controls.c aprs_editor.c aprs_geo.c aprs_view.c aprs_adl_build.c modchip.c ../aprs_gps.c ../settings/runtime.c ../settings/preferences.c ../aprs_packet.c -o $@
# The same UI with settings storage and a bank of 32 channels (test_bank32/aprs_bank.inc); the older tests do not run here.
$(BUILD)/test_aprs_target_store: $(BUILD)/test_aprs_target $(BUILD)/test_aprs_target_modchip test_bank32/aprs_bank.inc ../settings/journal.c ../settings/journal.h
	$(HOSTCC) $(CFLAGS) -Wno-unused-function -Wno-unused-variable -DAPRS_UI_HOST_TEST -DCOMPANION -DAPRS_STORAGE_ENABLE -DAPRS_BANK -Itest_bank32 test_aprs_target.c aprs_controls.c aprs_editor.c aprs_geo.c aprs_view.c aprs_adl_build.c modchip.c ../aprs_gps.c ../settings/runtime.c ../settings/journal.c ../settings/preferences.c ../aprs_packet.c -o $@
$(BUILD)/test_aprs_adl: test_aprs_adl.c aprs_adl_build.c aprs_adl_build.h aprs_adl.h aprs_view.h panel_layout.h | $(BUILD)
	$(HOSTCC) $(CFLAGS) test_aprs_adl.c aprs_adl_build.c -o $@
$(BUILD)/test_aprs_editor: test_aprs_editor.c aprs_editor.c aprs_editor.h aprs_geo.c aprs_geo.h ../settings/preferences.c ../aprs_packet.c | $(BUILD)
	$(HOSTCC) $(CFLAGS) test_aprs_editor.c aprs_editor.c aprs_geo.c ../settings/preferences.c ../aprs_packet.c -o $@
$(BUILD)/test_modchip: test_modchip.c modchip.c modchip.h aprs_adl_build.c aprs_adl_build.h aprs_adl.h panel_layout.h | $(BUILD)
	$(HOSTCC) $(CFLAGS) test_modchip.c modchip.c aprs_adl_build.c -o $@
$(BUILD)/test_fbz: test_fbz.c fbz.c fbz.h | $(BUILD)
	$(HOSTCC) $(CFLAGS) test_fbz.c fbz.c -o $@
check: $(BUILD)/test_aprs_target_store $(BUILD)/test_fbz $(BUILD)/test_modchip $(BUILD)/test_aprs_target_modchip $(BUILD)/test_aprs_adl $(BUILD)/test_aprs_editor $(BUILD)/test_aprs_view $(BUILD)/test_dashboard $(BUILD)/test_uiprobe $(BUILD)/test_homebadge $(BUILD)/test_aprs_controls $(BUILD)/test_aprs_target $(BUILD)/test_aprs_screen
	$(BUILD)/test_fbz
	$(BUILD)/test_modchip
	$(BUILD)/test_aprs_adl
	$(BUILD)/test_aprs_editor
	$(BUILD)/test_aprs_view
	$(BUILD)/test_dashboard
	$(BUILD)/test_uiprobe
	$(BUILD)/test_homebadge
	$(BUILD)/test_aprs_controls
	$(BUILD)/test_aprs_target
	$(BUILD)/test_aprs_target_modchip
	$(BUILD)/test_aprs_target_store
	$(BUILD)/test_aprs_screen

.PHONY: preview
preview: $(BUILD)/preview
$(BUILD)/preview: preview.c layout.c layout.h ../modules/ui-demo/demo.c ../modules/ui-demo/demo.h ../platform/module_ui.h | $(BUILD)
	$(HOSTCC) -std=c99 -Wall -Wextra -Werror $(filter %.c,$^) -o $@
$(BUILD)/preview: panel_layout.h aprs_head_title.h

.PHONY: screen-preview
screen-preview: $(BUILD)/screen-preview
$(BUILD)/screen-preview: screen_preview.c aprs_screen.c aprs_screen.h aprs_editor.h aprs_view.h | $(BUILD)
	$(HOSTCC) -std=c99 -Wall -Wextra -Werror $(filter %.c,$^) -o $@

$(BUILD)/test_aprs_screen: aprs_screen.c aprs_screen.h test_aprs_screen.c aprs_editor.h aprs_view.h | $(BUILD)
	$(HOSTCC) $(CFLAGS) $(filter %.c,$^) -o $@

.PHONY: adl-preview
adl-preview: $(BUILD)/adl_preview
$(BUILD)/adl_preview: adl_preview.c aprs_adl_build.c aprs_adl_build.h aprs_adl.h aprs_view.c aprs_editor.c aprs_editor.h aprs_geo.c ../settings/preferences.c ../aprs_packet.c | $(BUILD)
	$(HOSTCC) $(CFLAGS) adl_preview.c aprs_adl_build.c aprs_view.c aprs_editor.c aprs_geo.c ../settings/preferences.c ../aprs_packet.c -o $@
