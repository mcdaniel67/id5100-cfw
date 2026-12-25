# Roadmap

What stands between this tree and a stable release, then what comes later. Topic notes
explain designs and evidence. What each radio runs and the install receipts are private.

**Features are frozen until the release checks pass.** Fix what they find; put new ideas
under [Later](#later).

Rules: Icom's firmware stays the driver layer and we add behavior on proven hooks. Preserve
stock voice operation, settings and the recovery path. Fail closed on uncertain GPS, channel,
clock or resource state. Keep armed state visible on the radio. Batch behavior changes into one
build, so the radio is qualified once. The **companion** profile (with the XIAO) is the primary
path; standalone stays supported from the same tree.

## Release checks

Check an item off with the build it passed on, and update the topic note that called it
unchecked. Host tests do not count here.

### At the radio, no transmitting

- [ ] **Basics:** menus, OK, Back, volume, squelch, both dials, memories, stock Version page.
- [ ] **APRS stays off** after a power cycle when it was off.
- [ ] **Leaving APRS** after a power cycle returns to the earlier frequency, on A and on B.
- [ ] **APRS screens:** Last Heard by touch on A and B, station details, Radar, Back; a Mic-E
      station, an object and a received message shown correctly ([APRS UI](APRS-UI.md#last-heard)).
- [ ] **MENU > Modchip:** address and build shown; Remote control Off, 30 min and Always;
      Always holds after a power cycle; with no XIAO it says No device found.
- [ ] **Phone page on a real phone:** tune, memory edit and undo, one setting, APRS and Ships tabs.
- [ ] **A setting changed from the phone** survives a power cycle.
- [ ] **Radio pages:** both bands' signal and frequency while tuning and scanning
      ([driving pages](DRIVING-PAGES.md)).

### Bench measurements, no transmitting

- [ ] **Ships** from antenna to phone page ([AIS](APRS-RADAR.md#ais-ships)). MAIN records them on a radio;
      the XIAO half is left.
- [ ] **APRS on side B:** one session decoded nothing in about 12 minutes while A then heard
      ten packets in one. Real packets on B, or the cause.
- [ ] **9600 baud packet:** a real packet, or label it experimental. It uses the filter that
      could not read ships.
- [ ] **XIAO restarts:** late start, reboot while linked, router outage (the Wi-Fi watch),
      power-up together with the radio.
- [ ] **Soak:** several hours with remote control on: link errors, lost packets, free memory. Nine
      receive errors once came during a run that saved settings.

### Transmitting

Needs the owner's authorization for that session. Dummy load first.

- [ ] **Voice** on both sides, with APRS off and on.
- [ ] **Beacon Now**, decoded independently; the APRS page stays or returns.
- [ ] **AUTO:** cadence, waiting for a busy channel, giving way to PTT, activity on the other band.
- [ ] **Safety stops:** the dead-man timeout ends a burst when the service stalls; a debug-cable
      disconnect during a burst changes nothing.
- [ ] **SmartBeaconing:** decode of the course and speed frame, then cadence.
- [ ] **APRSdroid:** position, status and message sent through the phone TNC, and an ACK back.

### Driving

- [ ] A normal drive with AUTO on: position, course, GPS loss and recovery. Watch for the
      **truck reboot during voice PTT** the owner reported once; cause unknown, vehicle start/stop power
      suspected.

### Then

- [ ] Release tag. An owner decision, separate from publishing source.

## Known issues

These do not block a release.

- Debug-cable replies stall for about 2 s once in some 400. The tools recover and the radio is
  unaffected. Cause unproven.
- APRSdroid can crash if it beacons before Bluetooth is up (`ble-uart-profiles` null pointer,
  `BluetoothLETnc.scala:342`). The fault is in the app.
- The Weather and Network pages name side A even when APRS is on side B.
- Some spots on Home send no touch at all: the head has no zone there.
- The XIAO is powered from its own 5 V. Do not power it from the radio until the off-state current
  path is understood ([hardware](HARDWARE.md)).

## Later

**Radio features**
- Ship names (AIS messages 5 and 24).
- Band scope with a waterfall on the phone page.
- DMR receive monitor. On hold.
- Message ACK, retry and QSY. Sending an ACK needs its own authorization rules.
- Beacon on B while A has focus.
- Traffic graph as an APRS page.

**Platform**
- Application checksum at boot, falling into the stock update server on a mismatch.
- CI cross-build with `rx-elf-gcc`, so guard tests stop skipping.
- One `stock_map.h` for the stock addresses read, byte-identical.
- One UI toolkit for MAIN pages, sharing layout with the head painters.
- Live UI traces ([HEAD-UI](HEAD-UI.md)); tap latency (about 260 ms to a screen change).
- Isolated or switched XIAO power.

**Ideas, not planned:** head framebuffer mode (works, slow),
SD logging through stock's file queue ([SD-FAT](SD-FAT.md)), Rust head firmware,
a [UT-133 socket board](../hardware/ut133-esp32/README.md).

Out of scope: replacing stock MAIN firmware. The RF chain, per-unit calibration and the
licensed vocoder are unmapped and would need full RF re-verification.
