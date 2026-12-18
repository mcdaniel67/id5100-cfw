# Offline tests only. ESP-IDF builds use CMake.
BUILD ?= ../../work/xiao-host
CFLAGS := -std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined
LINK1 := -DLINK_DUPLEX
LINK2 := $(LINK1) -DLINK_MSG
LINK3 := $(LINK2) -DLINK_INPUT
.PHONY: host-check
host-check:
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) test_apps.c main/apps.c -o $(BUILD)/apps
	$(BUILD)/apps
	$(CC) $(CFLAGS) -DFBZ_FRAME=128 -DPARSER_MAX=138 test_app_link.c main/apps.c main/app_link.c ../../target/ui/fbz.c -o $(BUILD)/app_link
	$(BUILD)/app_link
	$(CC) $(CFLAGS) -DFBZ_FRAME=128 -DPARSER_MAX=138 -DLINK_MSG -DLINK_INPUT -DLINK_FAST -DLINK_COMPANION test_app_link.c main/apps.c main/app_link.c ../../target/ui/fbz.c -o $(BUILD)/launcher
	$(BUILD)/launcher
	$(CC) $(CFLAGS) test.c -o $(BUILD)/frame
	$(CC) $(CFLAGS) test_link.c -o $(BUILD)/link0
	$(CC) $(CFLAGS) $(LINK1) test_link.c -o $(BUILD)/link1
	$(CC) $(CFLAGS) $(LINK2) test_msg.c ../../target/aprs_message.c ../../target/aprs_packet.c -o $(BUILD)/msg
	$(CC) $(CFLAGS) test_peer.c -o $(BUILD)/peer0
	$(CC) $(CFLAGS) $(LINK1) test_peer.c -o $(BUILD)/peer1
	$(CC) $(CFLAGS) $(LINK2) test_peer.c -o $(BUILD)/peer2
	$(CC) $(CFLAGS) $(LINK3) test_peer.c -o $(BUILD)/peer3
	$(CC) $(CFLAGS) test_remote_in.c -o $(BUILD)/remote
	$(CC) $(CFLAGS) $(LINK3) test_remote.c -o $(BUILD)/input
	$(CC) $(CFLAGS) $(LINK3) -DLINK_FAST -DLINK_COMPANION -DPARSER_MAX=128 test_fast.c -o $(BUILD)/link4
	$(CC) $(CFLAGS) $(LINK3) -DLINK_FAST -DLINK_COMPANION -DLINK_APPS -DPARSER_MAX=138 test_fast.c -o $(BUILD)/launcher_fast
	$(BUILD)/launcher_fast
	set -e; for t in frame link0 link1 msg peer0 peer1 peer2 peer3 remote input link4; do $(BUILD)/$$t; done
