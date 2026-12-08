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
pair is pinned as the rollback. [Bench steps](../docs/PLATFORM-VALIDATION.md#confirmation-key-bench-build)

## Earlier 1.43 baseline

**MAIN 1.43-E00 / NI7O3 / 9600 baud**, independently read on the connected
radio. Owner reports the revised APRS UI is usable and the radio is sending.
Latest bounded sample at **6530140 ms (~1 h 49 min) uptime**: GPS valid,
armed, IDLE/fault 0, **32 completed local bursts**, zero skips, pending clear,
RX RUN with **447 frames and zero overruns**. Debug DLK1 showed zero RX/TX
recovery resets and UART errors. This is repeated-operation evidence from
counters, not a continuously logged soak or proof every burst reached APRS-IS.
UI suspend/resume counters were zero, so TX-time screen behavior remains
unresolved. No new transmission was requested for the documentation pass.

- F3 blank last slot opens APRS; explicit QUICK ARM/DISARM, stock Back.
- Five content rows plus Back marker and command row: state, GPS/locator,
  local TX count/age, next/pending reason/age, RX count/overruns/latest callsign.
- Head title remains **Version**. A TX-time screen flicker was owner-reported;
  a MAIN screen push was not captured. Ownership now suspends for a deeper
  stock screen and resumes only at the exact saved depth. Device qualification
  of that specific transition remains open.
- Timed RUN1 revision 4, one pending beacon, 500 ms clear + 0–500 ms jitter,
  fresh GPS at attempt, both-band busy gate retained, RX pause/ack/resume.
- Boots disarmed. Leaving the page preserves arming. No automatic boot arming,
  saved APRS configuration or separate Beacon Now action exists yet.

## Independent delivery evidence

Owner supplied the APRS-IS station detail for **baseline 1.42**:
`NI7O-9>AP5100 via WIDE1-1,qAR,W7ACC-10`, comment `NI7O`, at
**2026-12-04 10:17:16 PST**. W7ACC-10 reported direct RF reception at 12.6 miles.
The reported position matched the measured-position beacon. An earlier fresh
report at 10:11:13 appeared through K7NWS-2. This establishes RF-to-iGate-to-
APRS-IS delivery; it is owner-supplied station evidence, not our raw IQ decode.
The changed 1.43 UI has owner acceptance and a local completed burst; that is
not a separate captured RF qualification for every new build.

## 1.43 build receipt

1.43 updater is generated locally as
`work/patcher/platform-integrated-1.43.exe`, SHA-256
`ff1550d2ebe5c9ce7d6a9d3d397a13e6fcbce5211f1b0c71cd113dd78f4ad389`.
It is not published. Payload 16372 bytes; RX writable state 3544 bytes.

At packaging: platform/module/service checks, seven sanitized UI programs,
252 Python tests (15 skipped), independent unpack/diff and MAIN install
selection passed. Protected tail and other CPU images identical; five hooks
and five API branches verified. A stale-object defect in 1.41 was corrected
in 1.42 by clean release builds, generated dependencies and inspection of the
actual compiled UI revision guard. Do not reuse 1.41.

These counts describe the owner workspace with its optional fixtures/toolchain.
Fresh source-only checkouts skip vendor- and toolchain-dependent tests; use
[BUILD.md](../docs/BUILD.md) to run the appropriate checks and report skips.

## Source publication

The cleaned source tree is published privately at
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
- GPS loss/recovery, voice/menu/mode changes, long busy periods, debug cable
  loss, cold/warm boots and driving need a documented acceptance matrix/soak.
- MAIN recovery was demonstrated after a failed Wine install. The resident
  loader answered during the white-screen cycle and the radio returned to
  1.55-E00. Physical QUICK and native MAIN updates have hardware evidence.
  [MAIN recovery](BOOT-BLOCK.md)
- Native head updates are verified on the bench radio. The independent
  debug board still needs under-reset attach, matching backups, and a
  restore drill. The updater rollback has emulator evidence. [Head recovery](HEAD-UI.md)
- Private source publication and general-use firmware release are separate
  gates. No firmware/updater artifact is distributed by this repository.

Evidence details: [pending runner](APRS-SERVICE.md),
[UI implementation/review](APRS-UI.md),
[GPS](GPS-LIVE.md), [RX](APRS-RX.md),
[debug recovery](DEBUG-CHANNEL.md), [stock restore](BOOT-BLOCK.md).

## Settings evidence

The owner confirmed that a 60-second interval survived a reboot on the
storage candidate. Other settings, corrupted slots and interrupted writes
remain in the bench matrix. [Settings acceptance](../docs/STAGED-UPDATE.md)
