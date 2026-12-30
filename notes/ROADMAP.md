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
      Always holds after a power cycle.
- [ ] **Phone page on a real phone:** tune, memory edit and undo, one setting, APRS and Ships tabs.
- [ ] **A setting changed from the phone** survives a power cycle.
- [ ] **Radio pages:** both bands' signal and frequency while tuning and scanning
      ([driving pages](DRIVING-PAGES.md)).

### Bench measurements, no transmitting

- [ ] **Ships** from antenna to phone page ([AIS](APRS-RADAR.md#ais-ships)). MAIN records them on a radio;
      the XIAO half is left.
- [ ] **9600 baud packet:** a real packet, or label it experimental. It uses the filter that
      could not read ships.
- [ ] **Wi-Fi watch:** after a router outage the page comes back by itself.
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
- Some spots on Home send no touch at all: the head has no zone there.

## Later

**Movable APRS shortcut**

- [x] Implement the [Home key trial](APRS-UI.md#home-key-trial) and host tests for
      the editor, storage, label and input paths. Release builds keep F-3 position 5.
- [x] Cycle all three F pages on the bench and compare free and occupied labels to the picker.
- [ ] Verify reassignment and physical touches on each page and both sides on a bench radio.
      Check stock assignments, mode changes, reboot and return to the original frequency.
- [x] Move from pin selection directly to explicit save confirmation. Exercise the controls through simulated restart.
- [x] Build the [APRS swap trial](APRS-UI.md#aprs-swap-trial) with a named preview and restore option.
- [x] Verify F-1/3 APRS and F-3/5 MW labels on the bench and preview another pin.
- [x] Build the [multiple-swap picker](APRS-UI.md#multiple-swaps) and exercise persistence on the host.
- [ ] Qualify multiple swaps on the bench.
      Preview the displaced function. Keep labels, tap and hold actions together,
      honor mode restrictions and check remote access against the resulting action.
- [ ] Investigate offering APRS directly in the stock function editor.

**Next goal — DMR receive monitor**

- [x] Find repeater sync candidates and repeated timing in synthetic dibits.
      Run `python3 -m tools.aprs.dmr_bursts < sliced.txt` with digits 0–3
      in air order and ? for a missing symbol. Both polarity interpretations
      remain possible. No audio or caller is inferred.
- [x] Decode repeated color codes and data types from synthetic discriminator
      WAV snapshots with exact slot-type parity checks. Run
      `python3 -m tools.aprs.dmr_slice < clip.wav | python3 -m tools.aprs.dmr_slot`.
      Test one continuous clip at a time. A 1024-sample snapshot at 9600 Hz
      covers 107 ms and can miss both syncs.
- [x] Read group voice headers and terminators marked clear in synthetic
      repeater clips. See [offline call decoder](DMR.md) for commands and limits.
- [x] Add bounded continuous clips to the integrated receiver. Check for
      overruns and torn reads. See [bench setup](DMR.md#receive-bench).
- [x] Verify side A tuning, two complete clip downloads and return to APRS
      through the dial counter on hardware. Confirm saved settings survived.
- [x] Exercise optional single-bit payload repair against synthetic bursts.
- [ ] Check the physical dial, DMR label and return to APRS on the front panel.
- [ ] Trigger on the receiver with pre-roll to catch headers before the
      serial host can respond. Measure missed calls between clips.
- [ ] Capture clear conventional repeater group calls on side A. Compare
      offline decoder output with independently labelled samples. Cover both
      slots, gaps, noise and a missed header. Sync alone must never identify a caller.
- [ ] Show slot, color code, source and talkgroup only when validated.
      Exercise call expiry, return to FM, APRS ownership and PTT handling
      before enabling a live monitor. Evaluate speaker audio separately.

**Radio features**
- Ship names (AIS messages 5 and 24).
- Band scope with a waterfall on the phone page.
- Message ACK, retry and QSY. Sending an ACK needs its own authorization rules.
- Beacon on B while A has focus.
- Traffic graph as an APRS page.

**Platform**
- Application checksum at boot, falling into the stock update server on a mismatch.
- CI cross-build with `rx-elf-gcc`, so guard tests stop skipping.
- One `stock_map.h` for the stock addresses read, byte-identical.
- One UI toolkit for MAIN pages, sharing layout with the head painters.
- Live UI traces ([HEAD-UI](HEAD-UI.md)); tap latency (about 260 ms to a screen change).

**Ideas, not planned:** head framebuffer mode (works, slow),
SD logging through stock's file queue ([SD-FAT](SD-FAT.md)), Rust head firmware,
a [UT-133 socket board](../hardware/ut133-esp32/README.md).

Out of scope: replacing stock MAIN firmware. The RF chain, per-unit calibration and the
licensed vocoder are unmapped and would need full RF re-verification.
