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
