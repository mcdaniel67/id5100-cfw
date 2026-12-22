# Roadmap

One prioritized work order. Topic notes explain designs and evidence; the
current checkpoint (what each radio runs, install receipts) is private and
stays out of this public repository.

Rules: refactors must rebuild the current images byte for byte and need no
bench cycle. Behavior changes are batched into one build so the radio is
re-qualified once. Icom's firmware stays the driver layer and we add behavior
on proven hooks. Preserve stock voice operation, settings and the recovery
path. Fail closed on uncertain GPS, channel, clock or resource state. Keep
armed state and explicit actions visible on the radio.

Hardware direction: the **companion (modchip)** profile is the primary path.
Standalone stays a supported build profile (no `--link-msg`), built from the
same tree, for radios without a XIAO.

## 1. Companion (modchip)

[Companion apps](../docs/APPS.md) run in the XIAO build and host simulator.
Prioritize [application mode latency](../docs/APPS.md#next-steps-for-application-mode).
Buffered reception and 153,600-baud app sessions work on the bench
([LINK](LINK.md#burst-app-sessions-launcher-profile)). Measure physical
input-to-LCD timing before evaluating local rendering on MAIN.

Setup and scope: [Companion setup](../docs/COMPANION.md). Link design:
[LINK](LINK.md).

- [x] Boot with the XIAO absent, then plug it in: the radio runs normally;
      MENU > Modchip opens but shows no linked device until the XIAO answers
      live traffic.
- [ ] Launch apps from MENU > Modchip: works on the bench with injected keys
      (0.38 s to open; navigation, app Back and exit to MENU). Still check
      physical keys, the on-screen OK zone, LCD timing and session timeout.
- [ ] Debug-port replies stall for ~2 s during app launches (3 in 4 injected
      launch cycles; none in 98 large reads, 582 small reads or 13 page
      switches without a launch). DLK1 recovers each one; app data is
      unaffected. Suspects: `try_tx` writes TDR5 before TIE, the order that
      lost TXI4 edges, or something in SCI4 start-up. Cause unproven.
- [ ] MENU > Modchip with no peer now says Searching... for 15 s, then No
      device found (host tests; check on hardware).
- [ ] XIAO late and rebooting; simultaneous power-up from radio 12 V; warm
      restart; unload then a remote update; APRS regression pass (any TX only
      with owner authorization, dummy load).
- [ ] Received APRS at 153,600: drop counts under real traffic.
- [ ] Tap latency (~260 ms to a screen change): find where the time goes
      after MAIN applies the press before changing poll or reply timing.
- [ ] Unverified inputs: HOME off Home, QUICK outside `1D`, long press, dials.
- [ ] MENU > Modchip on hardware: grant/revoke and messages from the page,
      IP/build shown, 153,600 held while the page is open.
- [ ] XIAO power, longer term (after the chip proves its use): interim is
      5 V from a buck on radio 12 V. Then identify any off-state current path
      (radio switched off with DC still live), choose isolation or switched
      power, and verify independent USB recovery and power sequencing.
- [ ] Head framebuffer mode (FBZ, `--fb`): kept as a platform for future
      head UI. Works on the bench but slow (~6 updates/s) and tearing.
- [ ] With separate owner authorization: dummy-load decode and an APRSdroid
      ACK round trip for phone messaging.
- [ ] Revisit APRSdroid functionality end to end (owner agenda): what
      APRSdroid expects from a KISS TNC beyond received frames (TX, messaging,
      ACKs, beacons from the phone), and what the radio side should own.
      Known bug: `ble-uart-profiles` null-pointer crash in
      `BluetoothLETnc.scala:342` when a beacon fires before the link is up.
- [ ] Recorded soak and closed-case range test.

Future: the resident link v1 with XIAO-driven pages
([LINK](LINK.md#resident-link-v1-proposal-not-built), a proposal).

## 2. UI test suite and toolkit

Goal: end-to-end tests that cover nearly all of the UI, and a reusable UI
toolkit on top of the same pieces.

- [x] Simulated E2E UI tests through the head image and renderer
      (`tools/headsim/screen.py` decodes the head fonts; `tests/test_ui_e2e.py`
      drives the host-built MAIN UI): head identity matrix, APRS side on A and
      B with channel cycling and restoration, Last Heard/list/detail, Radar,
      MENU > APRS edit/cancel/Apply and units, MENU > Modchip with and without
      a peer, AUTO/BEACON render/focus and Back paths. Builds the head image
      from the extracted stock head at test setup (or uses ID5100_HEAD_IMAGE);
      skips without that input, Arm tools, Unicorn or a host compiler.
- [ ] Optional `uiprobe` traces for MAIN-side input evidence and a live
      Tier 3 run through the XIAO (input events only, no TX/settings/flash;
      design in [HEAD-UI](HEAD-UI.md)).
- [x] Assertions on rendered screens (text, inverted focus row, buttons)
      rather than RAM offsets, so they survive refactors.
- [ ] A shared UI toolkit (lists, panels, buttons, editors) for MAIN pages,
      extracted from `target/ui/` once the E2E suite guards it. The suite
      shows it must own one set of geometry/layout primitives shared with the
      draw-list/head painters, one focus/inversion contract, and the screen
      reader seam.

## 3. Desk work (no radio)

- [ ] CI cross-build with `rx-elf-gcc`, platform verifier and image audit, so
      guard tests stop skipping.
- [ ] Byte-identical refactors: one `stock_map.h` for every stock address
      read (with evidence note); flatten the `link0.c` variant `#ifdef`s to
      the shipped link4 (needs the XIAO peer tests reworked).
- [ ] Release tags: none exist. Tagging is an owner decision, separate from
      source publication.

## 4. Bench session (owner present)

- [ ] Non-TX daily-use checks: Menu, OK, Apply, Back, stock Version, RMU1
      load/unload, editor cancel, boot/reset, GPS loss and recovery.
- [ ] App CRC check in `plat_entry`; mismatch enters the stock boot server.
      Prove it with a deliberately corrupted image.
- [ ] Main-loop stall maxima on the radio status page (`combined.py status`
      already reports `main_loop`).
- [ ] Dual-side APRS: dial ownership, restoration, Radar and menus on both
      sides, disarmed; compare private label matches against memory IDs.
- [ ] [Radio pages](DRIVING-PAGES.md) disarmed: both bands' RSSI and
      frequency during manual tuning and memory scan, Back and receiver
      backlog. Validate live directory ranges and received weather.
- [ ] [Radar and regional receive profiles](APRS-RADAR.md): both dials,
      detail and Back, tune mismatch and return to Bell 202. Measure samples,
      overruns and real 9600 CRCs with independent receive evidence.
- [ ] Built and host-tested, not yet seen on a radio
      ([APRS UI](APRS-UI.md#last-heard)): Mic-E position, speed and status
      against an independent decoder; objects; kept positions; Nearest order;
      a received message (card, unread count, page) direct and via a gateway.
- [ ] SmartBeaconing disarmed: GPS motion estimate on a drive. Armed, with
      separate TX authorization: dummy-load decode of the course/speed frame,
      then cadence.
- [ ] Stock AD0 coexistence, squelch and CRC-good reception on B.
- [ ] Page drops to home on an automatic burst: confirm the stock pop with a
      UIV1/depth capture around one dummy-load Beacon Now. Deferred by owner.

## 5. Qualify and release

- [ ] Channel busy and re-busy, other-band activity, voice PTT during a burst,
      RX load, debug disconnect.
- [ ] Owner-reported truck reboot during voice PTT with AUTO on: suspected
      vehicle stop/start power interruption, unconfirmed; cause unknown. Host
      PTT interruption and delayed stock release pass.
- [ ] Opposite-band carrier gating, independent of stock TX ownership.
- [ ] Settings persistence under load; interrupted-write case.
- [x] Owner-confirmed successful multi-day driving with the dashboard
      configured.
- [ ] Recorded stationary soak and drive receipts (acceptance matrix).

Host tests and past RF success do not replace these device checks.

## 6. Platform, later

1. Receive on band B (AN0, ADC unit 0) so B can be the data side; beacon on
   B while A has focus (dummy load; voice on A always wins).
2. Message ACK/retry and QSY. Receiving works in host tests; sending an ACK
   needs its own authorization rules (compare [LINK](LINK.md#phone-messaging)).
3. An on-radio SD log would need stock's file-job queue ([SD-FAT](SD-FAT.md)).
4. APRS as a native section of the stock menu (MAIN list + descriptors, head
   labels).
5. Rust head firmware on a spare (Cortex-M3), starting read-only and speaking
   the stock link protocol. MAIN stays C.
6. A second RMU1 app on the shared input and layout API
   ([module development](../docs/DEVELOPMENT.md)).

The external [DATA jack alternative](ESP32-BLE.md) needs debug/KISS sharing
on SCI5. The UT-133 socket's UART is MAIN SCI6; a board for it is sketched in
[hardware/ut133-esp32](../hardware/ut133-esp32/README.md) (conjecture).

Out of scope: replacing stock MAIN firmware. The RF chain, per-unit
calibration and the licensed vocoder are unmapped and would need full RF
re-verification.
