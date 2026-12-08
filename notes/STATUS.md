# Current status and evidence

This is the authority for the current checkpoint. README summarizes it;
ROADMAP contains work order; OVERVIEW contains technical contracts. Build-
specific notes retain historical receipts and must not override this page.

## Current checkpoint

The bench radio runs **MAIN 1.58-E00 and CONTROLLER 1.25-000** with NI7O4
debug at 9600 baud. APRS opens from F3. APRS and RMU1 modules share the
dashboard, list, detail and editor layouts. The head preserves the stock
right-side controls and adds Menu, OK or Apply where the current page
advertises an action. The owner reported the new layout feels smooth.
The individual confirmation and Back paths still need a recorded panel test.

Both CPUs were installed with the native Linux tools. MAIN readback matched
34,560 bytes, covering changed and reference blocks. The head acknowledged
128 comparisons, 4,129 writes and the checksum, then returned `EXIT`. Both
versions held after the normal reboot. The previous MAIN 1.57 and head 1.24
pair is pinned as the rollback ([rollback](../docs/INSTALL.md#rollback)).

## Operating evidence

**RF to APRS-IS, 1.42:** owner-supplied APRS-IS detail
`NI7O-9>AP5100 via WIDE1-1,qAR,W7ACC-10` at 2026-12-04 10:17:16 PST, heard
direct at 12.6 miles, position matching the measured beacon; an earlier
report went through K7NWS-2. This is station evidence, not our own IQ decode.

**Repeated operation, 1.43:** at ~1 h 49 min uptime, GPS valid, armed,
fault 0, 32 completed local bursts, zero skips, RX 447 frames with zero
overruns, no debug-link recovery resets or UART errors. Counter evidence, not
a logged soak or proof that every burst reached APRS-IS. UI suspend/resume
counters were zero, so the owner-reported TX-time flicker is unexplained.

Builds 1.44–1.58 changed settings, UI and platform. They have bench, install
and readback evidence but no fresh APRS-IS capture. Timing contract (RUN1
rev 4): one pending beacon, 500 ms clear plus 0–500 ms jitter, fresh GPS at
attempt, both-band busy gate, RX pause/ack/resume, boot disarmed.

Release builds are clean (a stale object broke 1.41) and audit the actual
guard bytes. Fresh source-only checkouts skip vendor- and toolchain-dependent
tests; report skips ([BUILD](../docs/BUILD.md)).

## Source publication

The cleaned source tree is public at
[mcdaniel67/id5100-cfw](https://github.com/mcdaniel67/id5100-cfw), under MIT for
original project material. Source-only history and remote host CI passed;
[publication receipt](../docs/PUBLISHING.md). Vendor binaries/captures and
private radio data remain excluded. This does not qualify a general firmware
release or close the device gaps below.

## Release limits

- Station settings and Beacon Now are implemented. One persistence case has
  hardware evidence. RX is fixed to A and APRS frequency remains 144.390 MHz.
  Both-band busy inhibition can block on the other band.
- Last Heard is implemented. Distance and bearing still need hardware
  validation. Messages and SmartBeaconing remain future work.
- No ISR dead-man yet: whether anything releases TX if foreground code hangs
  while keyed is untested (roadmap B/C). Do not leave AUTO armed unattended.
- GPS loss/recovery, voice/menu/mode changes, long busy periods, debug cable
  loss, cold/warm boots and driving need a documented acceptance matrix/soak.
- MAIN recovery was demonstrated after a failed Wine install. The resident
  loader answered during the white-screen cycle and the radio returned to
  1.55-E00. Physical QUICK and native MAIN updates have hardware evidence.
  [MAIN recovery](BOOT-BLOCK.md)
- Native head updates are verified on the bench radio. The independent
  debug board still needs under-reset attach, matching backups, and a
  restore drill. The updater rollback has emulator evidence. [Head recovery](HEAD-UI.md)
- Public source publication and general-use firmware release are separate
  gates. No firmware/updater artifact is distributed by this repository.

Evidence details: [pending runner](APRS-SERVICE.md),
[UI implementation/review](APRS-UI.md),
[GPS](GPS-LIVE.md), [RX](APRS-RX.md),
[debug recovery](DEBUG-CHANNEL.md), [stock restore](BOOT-BLOCK.md).

## Settings evidence

The owner confirmed that a 60-second interval survived a reboot on the
storage candidate. Other settings, corrupted slots and interrupted writes
remain in the bench matrix. [Settings storage](SETTINGS-STORAGE.md)
