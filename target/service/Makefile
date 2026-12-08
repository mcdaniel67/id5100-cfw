ROOT := ../..
BUILD ?= $(ROOT)/work/service-check
CC ?= cc
RXCC := $(HOME)/rx/bin/rx-elf-gcc
CFLAGS := -std=c99 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined
RUNFLAGS := -DBEACON_BUILD -DBEACON_HOST_TEST -DBEACON_DYNAMIC -DBEACON_AUTO -DBEACON_TIMED -DAPRS_STATE_ADDRESS=0x1c400u -Wno-int-to-pointer-cast
.PHONY: check host-check target-check settings-check
$(BUILD):
	mkdir -p $@
$(BUILD)/test_service: service.c service.h layout.h runner.h clock.h test_service.c | $(BUILD)
	$(CC) $(CFLAGS) service.c test_service.c -o $@
$(BUILD)/test_runner: test_runner.c runner.h service.c service.h layout.h clock.h ../beacon_run.c ../beacon_status.h ../beacon/test_beacon.c ../rx_target.c ../aprs_packet.c ../aprs_fixed.c | $(BUILD)
	$(CC) $(CFLAGS) $(RUNFLAGS) test_runner.c ../aprs_packet.c ../aprs_fixed.c -o $@
$(BUILD)/test_clock: clock.c clock.h layout.h runner.h service.h test_clock.c | $(BUILD)
	$(CC) $(CFLAGS) test_clock.c -o $@
$(BUILD)/test_legacy: test_legacy.c ../beacon_run.c ../beacon_status.h ../beacon/test_beacon.c ../rx_target.c ../aprs_packet.c ../aprs_fixed.c | $(BUILD)
	$(CC) $(CFLAGS) $(filter-out -DBEACON_TIMED,$(RUNFLAGS)) test_legacy.c ../aprs_packet.c ../aprs_fixed.c -o $@
$(BUILD)/test_status: ../modules/test_status_policy.c ../modules/status/status.c ../aprs_packet.c runner.h ../beacon_status.h | $(BUILD)
	$(CC) $(CFLAGS) -DMODULE_HOST_TEST ../modules/test_status_policy.c ../aprs_packet.c -o $@
$(BUILD)/test_profile: test_profile.c test_runner.c runner.h service.c service.h ../beacon_run.c ../beacon/test_beacon.c ../rx_target.c ../aprs_gps.c ../aprs_gps.h ../settings/runtime.c ../settings/preferences.c ../settings/runtime.h ../settings/preferences.h | $(BUILD)
	$(CC) $(CFLAGS) $(RUNFLAGS) test_profile.c ../aprs_packet.c ../aprs_fixed.c ../aprs_gps.c ../settings/runtime.c ../settings/preferences.c -o $@
$(BUILD)/test_gps: ../test_aprs_gps.c ../aprs_gps.c ../aprs_gps.h ../aprs_packet.c | $(BUILD)
	$(CC) $(CFLAGS) ../test_aprs_gps.c ../aprs_gps.c ../aprs_packet.c -o $@
check: host-check target-check
host-check: settings-check $(BUILD)/test_service $(BUILD)/test_runner $(BUILD)/test_clock $(BUILD)/test_legacy $(BUILD)/test_status $(BUILD)/test_profile $(BUILD)/test_gps
	$(BUILD)/test_service
	$(BUILD)/test_runner
	$(BUILD)/test_clock
	$(BUILD)/test_legacy
	$(BUILD)/test_status
	$(BUILD)/test_profile
	$(BUILD)/test_gps
target-check: | $(BUILD)
	$(RXCC) -mbig-endian-data -mcpu=rx610 -Os -ffreestanding -fno-builtin -Wall -Wextra -Werror -std=c99 -DBEACON_BUILD -DBEACON_DYNAMIC -DBEACON_AUTO -DBEACON_TIMED -DAPRS_STATE_ADDRESS=0x1c400u -c ../beacon_run.c -o $(BUILD)/timed_runner.o
	$(RXCC) -mbig-endian-data -mcpu=rx610 -Os -ffreestanding -fno-builtin -Wall -Wextra -Werror -std=c99 -c service.c -o $(BUILD)/service.o
	$(RXCC) -mbig-endian-data -mcpu=rx610 -Os -ffreestanding -fno-builtin -Wall -Wextra -Werror -std=c99 -c clock.c -o $(BUILD)/clock.o

settings-check:
	$(MAKE) -C ../settings check
