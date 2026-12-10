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

Tools: `target/modules/hangtest` and `tools/hang_bench.py` (receipts in
`work/hangtest/`). Radio at Home, APRS disarmed, no other module loaded.

- [x] Watchdog (read-only), 2026-12-08: off at runtime (TCSR `18`, TCNT static).
- [x] Unkeyed hang, 8 units: 2.32 s silent, no reset (~0.28 s per unit).
- [x] Keyed hang, 11 units, 144.390 low into a dummy load (owner-authorized):
      3.22 s, no reset, `12422`=`C0` and request `40` held across the hang;
      released normally afterwards. RF indicator not recorded.
- [ ] Non-TX daily-use checks: Menu, OK, Apply, Back, stock Version, RMU1
      load/unload, editor cancel, boot/reset, GPS loss and recovery.

## C. Build 1.59 (one bench cycle)

- [x] Dead-man (source, host-tested): the CMT0 IRQ counts 10 ms ticks since
      the last foreground pass; keyed (`12422` bit 7 or `11FDD`) for 1 s
      without a pass forces the proven watchdog reset. Stall maxima in
      `combined.py status` (`main_loop`).
- [x] Bench, 2026-12-08: unkeyed 8 units no reset (IRQ saw 2330 ms);
      keyed 11 units reset, back disarmed and fault-free. RF drop timing
      not recorded.
- [x] Fault classes (1.60, host-tested): a key timeout (pre-RF) retries
      after 60 s, at most three an hour; every other fault (ROUTE included:
      it is keyed carrier) stays latched until ARM/DISARM, clears only once
      the TX path is idle, and commands pressed during a clock fault drop.
- [ ] App CRC check in `plat_entry`; mismatch enters the stock boot server.
      Prove it with a deliberately corrupted image.
- [ ] Main-loop stall maxima on the status page (RAM and `combined.py` done).
- [ ] Full pre-flash checks ([BUILD](../docs/BUILD.md), [INSTALL](../docs/INSTALL.md)).

## C2. Build 1.60: drive feedback (2026-12-09)

- [x] Monitor default page, Menu → Station setup / Status details, F3
      `APRS!` while TX band or frequency holds a due beacon (host-tested).
- [x] One APRS list (Beacon now, Auto TX, stations, Settings, Status), five
      rows without help text, miles/km setting, plain `APRS` F3 label, About
      on the radio's Version page (1.63, host and head-simulator tested).
- [x] Last Heard page with AUTO latch and BEACON buttons on the stock touch
      zones 1D:0A / 1D:0C; knob walks buttons and stations (1.64).
- [x] Follow the stock Altitude/Distance unit (setting 173, byte 138FB).
- [ ] APRS as a native section of the stock menu (MAIN list + descriptors, head labels).
- [ ] Install and check on the head: layout, `!` glyph, menu paths.
- [ ] Page drops to home on an automatic burst. Confirm the stock pop with
      a UIV1/depth capture around one dummy-load Beacon Now, then keep or
      restore the view across our own burst (not after Back). Deferred by owner.
- [ ] TX on the configured band without moving VFO focus
      ([band control](APRS-SERVICE.md)); separate research and bench item.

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

1. **APRS side (owner-approved UI, 2026-12-09).** Band B, the right half of
   dual-watch home, becomes a DR-style APRS view; band A on the left stays
   voice. Monochrome, side by side; tap opens the full APRS screen. Design:
   [APRS-UI](APRS-UI.md#aprs-side). Head work on a non-truck unit; a bricked
   head is swapped from the other radios.
   1. [x] Trace dual-watch home in the head simulator; block tail `+0x340`
      is unread by home (`home_drill.py`, fuzz).
   2. [x] Draw-list head 1.26 paints the side when the APRS band is on
      144.390; stock otherwise (simulation). Bench: block-tail capture,
      then install on a non-truck radio.
   3. [x] Tap on the APRS half opens the APRS page (MAIN claims stock touch
      codes). The class `0x27` full screen remains future work.
   3a. [ ] Receive on band B (AN0, ADC unit 0) so B can be the data side.
   4. Beacon on B while A has focus (dummy load; voice on A always wins).
   5. Mic-E and course/speed, beacon-heard matching, sort, then messages.
2. Rust head firmware on the spare (Cortex-M3), starting read-only and speaking
   the stock link protocol. MAIN stays C: no usable Rust backend for RX.
3. A second RMU1 app on the shared input and layout API.
   [Module development](../docs/DEVELOPMENT.md)
4. GPS speed, course and time for SmartBeaconing and stationary decay.
   Coverage logging: `tools/coverage_log.py` (laptop, read-only) now; an
   on-radio SD log would need stock's file-job queue ([SD-FAT](SD-FAT.md)).
5. Own-packet-heard feedback, clearer data-band and mute controls; then
   messages, ACK/retry, QSY and KISS. [Comparison](APRS-UI.md#feature-comparison)
6. Phone link: an ESP32 on the DATA jack as a BLE KISS bridge, RX-only first.
   Needs debug/KISS sharing on SCI5 and, for TX, validation and rate limits
   on phone-supplied frames. The UT-133 socket's UART is MAIN SCI6, not the
   head: an ESP32 board there is designed in
   [hardware/ut133-esp32](../hardware/ut133-esp32/README.md) (conjecture).

Out of scope: replacing stock MAIN firmware. The RF chain, per-unit
calibration and the licensed vocoder are unmapped and would need full RF
re-verification.
