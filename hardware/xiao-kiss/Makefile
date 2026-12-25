# Offline tests only. ESP-IDF builds use CMake.
BUILD ?= ../../work/xiao-host
CFLAGS := -std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined
LINK := -DPARSER_MAX=140
.PHONY: host-check
host-check:
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) test_apps.c main/apps.c -o $(BUILD)/apps
	$(BUILD)/apps
	$(CC) $(CFLAGS) test_heard.c -o $(BUILD)/heard
	$(CC) $(CFLAGS) -O2 -D_DEFAULT_SOURCE test_ais_burst.c -lm -o $(BUILD)/ais
	$(CC) $(CFLAGS) -O2 -D_DEFAULT_SOURCE test_ais_rx.c -lm -o $(BUILD)/aisrx
	$(BUILD)/aisrx
	$(CC) $(CFLAGS) test.c -o $(BUILD)/frame
	set -e; for t in link peer remote fast; do $(CC) $(CFLAGS) $$([ $$t = fast ] || echo $(LINK)) test_$$t.c -o $(BUILD)/$$t; done
	$(CC) $(CFLAGS) test_wifi_watch.c -o $(BUILD)/watch
	$(BUILD)/watch
	$(CC) $(CFLAGS) $(LINK) test_kiss.c ../../target/phone_frame.c ../../target/aprs_packet.c -o $(BUILD)/kiss
	$(CC) $(CFLAGS) -DLINK_BAUD=9600u test_fast.c -o $(BUILD)/fast-9600
	$(CC) $(CFLAGS) test_remote_in.c -o $(BUILD)/slot
	$(CC) $(CFLAGS) test_radio_api.c -o $(BUILD)/radio
	set -e; for t in heard ais frame link peer kiss remote slot radio fast fast-9600; do $(BUILD)/$$t; done
