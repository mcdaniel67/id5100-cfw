# Roadmap

Current checkpoint and evidence: [STATUS.md](STATUS.md).
One prioritized work order lives here; topic notes explain designs and receipts.
Source publication and general firmware qualification are separate milestones.

Rule for this plan: refactors must rebuild the current image byte for byte and
need no bench cycle. Behavior changes are batched into one new build so the
radio is re-qualified once.

Principles: Icom's firmware stays the driver layer and we add behavior on
proven hooks. Preserve stock voice operation, settings and the recovery path.
Fail closed on uncertain GPS, channel, clock or resource state. Prefer RAM
experiments where the interface allows. Keep armed state and explicit actions
visible on the radio. Publish original source and guarded local generation,
never vendor images.

## Completed: clean source publication

Public repository [mcdaniel67/id5100-cfw](https://github.com/mcdaniel67/id5100-cfw),
MIT for original material, source-only history, host CI passing.
Procedure and receipts: [publishing guide](../docs/PUBLISHING.md).

## A. Desk work (no radio)

- [x] Host fault-injection tests for the integrated runner (`target/service`):
      key and route timeouts, TX lost, stalls, burst and release deadlines,
      clock and RX loss mid-stream, latch refusal, settings save blocking a
      due beacon, 32-bit millisecond wrap.
- [ ] CI cross-build with `rx-elf-gcc`, platform verifier and image audit, so
      guard tests stop skipping.
- [ ] Byte-identical refactors, each accepted by an unchanged 1.58 image:
      one `stock_map.h` for every stock address read (with evidence note);
      `beacon_run.c` reduced to the integrated variant; remove unused
      `aprs_lifecycle.c`; move experiment modules to `target/lab/`.
- [ ] Tags: `stable` on the 1.57 / 1.24 rollback pair, `next` on 1.58.

## B. Bench session (owner present)

Static prediction: the WDT is not running at runtime, so a hung main loop
would hold TX ([FIRMWARE-ARCH](FIRMWARE-ARCH.md#64-timers-and-tasks)).
Tools: `target/modules/hangtest` and `tools/hang_bench.py` (receipts in
`work/hangtest/`). Radio at Home, APRS disarmed, no other module loaded.

- [ ] `hang_bench.py watchdog` (read-only): is it a reset watchdog at runtime?
- [ ] `dbg.py load target/modules/build/hangtest.bin`, then
      `hang_bench.py spin --units 8` (no RF): calibrates seconds per unit and
      shows whether a hang resets the radio.
- [ ] Hang-while-keyed into a dummy load (**needs TX authorization**):
      `hang_bench.py keyed --units <~3 s> --dummy-load --authorized-by <owner>`.
      Watch the TX indicator or wattmeter for the whole gap. `txpath_after`
      still `C0` with no reset means nothing released TX. The module releases
      afterwards; `hang_bench.py release` or a power cycle if anything sticks.
- [ ] Non-TX daily-use checks: Menu, OK, Apply, Back, stock Version, RMU1
      load/unload, editor cancel, boot/reset, GPS loss and recovery.

## C. Build 1.59 (one bench cycle)

- [ ] ISR dead-man that drops TX when the foreground heartbeat stops, unless
      session B proves stock already covers a hang.
- [ ] Fault classes: pre-RF faults (key and route timeout) retry after a
      cooldown with an hourly cap; RF-on faults (deadline, stall, TX lost,
      clock, RX) stay latched until the operator clears them.
- [ ] App CRC check in `plat_entry`; mismatch enters the stock boot server.
      Prove it with a deliberately corrupted image.
- [ ] Main-loop stall counter on the status page.
- [ ] Full pre-flash checks ([BUILD](../docs/BUILD.md), [INSTALL](../docs/INSTALL.md)).

## D. Qualify and release

- [ ] Channel busy and re-busy, other-band activity, voice PTT during a burst,
      RX load, debug disconnect. Record build and radio configuration.
- [ ] Screen around an automatic burst, with UIV1 suspend/resume fields.
- [ ] Review opposite-band carrier gating independently of stock TX ownership.
- [ ] Settings persistence and cleanup under load; interrupted-write case.
- [ ] Stationary soak and a drive with the dashboard configured.
- [ ] Move `stable` to 1.59; tag the first source release with commit,
      toolchain and artifact hashes and any unperformed checks.

Existing host tests and past RF success do not replace these device checks.

## Side lane: ACARS airband receive

Receive only; no TX authorization involved. [ACARS](ACARS.md)

- [x] Integer decoder and head page, host-tested on synthetic audio.
- [ ] Demo: laptop decodes radio audio, `tools/acars/push.py` feeds the page.
- [ ] Confirm bit convention and BCS on real traffic.
- [x] In-radio RAM module: CMT3 + DTC sampler, decoder, page (host-tested).
- [x] Bench: DTC sampler runs at 9604/s; AN11 carries no AM audio, so
      in-radio decoding needs a hardware audio tap. [Result](ACARS.md)

## E. Platform, after release

1. Head recovery on the spare: debug-board attach under reset, matching full
   backups, an independent restore drill. No head work before this passes.
   [Head recovery](HEAD-UI.md)
2. Rust head firmware on the spare (Cortex-M3), starting read-only and speaking
   the stock link protocol. MAIN stays C: no usable Rust backend for RX.
3. A second RMU1 app on the shared input and layout API.
   [Module development](../docs/DEVELOPMENT.md)
4. GPS speed, course and time for SmartBeaconing and stationary decay.
5. Own-packet-heard feedback, clearer data-band and mute controls; then
   messages, ACK/retry, QSY and KISS. [Comparison](APRS-UI.md#feature-comparison)
6. Phone link: an ESP32 on the DATA jack as a BLE KISS bridge, RX-only first.
   Needs debug/KISS sharing on SCI5 and, for TX, validation and rate limits
   on phone-supplied frames. The stock UT-133 slot goes through the head and
   waits for head recovery.

Out of scope: replacing stock MAIN firmware. The RF chain, per-unit
calibration and the licensed vocoder are unmapped and would need full RF
re-verification.
