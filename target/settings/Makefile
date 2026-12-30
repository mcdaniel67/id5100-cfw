BUILD ?= ../../work/settings-check
CC ?= cc
CFLAGS := -std=c99 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined
.PHONY: check
$(BUILD):
	mkdir -p $@
$(BUILD)/test_settings: test_settings.c preferences.c preferences.h journal.c journal.h runtime.c runtime.h ../aprs_packet.c | $(BUILD)
	$(CC) $(CFLAGS) -DAPRS_UI_HOST_TEST -DAPRS_STORAGE_ENABLE test_settings.c preferences.c journal.c runtime.c ../aprs_packet.c -o $@
$(BUILD)/test_dataflash: test_dataflash.c dataflash.c runtime.h journal.h preferences.h ../ui/aprs_editor.h | $(BUILD)
	$(CC) $(CFLAGS) test_dataflash.c -o $@
check: $(BUILD)/test_dataflash $(BUILD)/test_settings
	$(BUILD)/test_dataflash
	$(BUILD)/test_settings

$(BUILD)/test_layout: test_layout.c test_settings.c preferences.c preferences.h journal.c journal.h runtime.c runtime.h ../aprs_packet.c ../ui/f_layout.h ../ui/f_codec.h | $(BUILD)
	$(CC) $(CFLAGS) -DAPRS_UI_HOST_TEST -DAPRS_STORAGE_ENABLE -DAPRS_F_SWAP -DAPRS_F_LAYOUT -DAPRS_HOME_KEY_TRIAL test_layout.c preferences.c runtime.c journal.c ../aprs_packet.c -o $@
.PHONY: check-layout
check-layout: $(BUILD)/test_layout
	$(BUILD)/test_layout
check: check-layout
