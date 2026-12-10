# Current status and evidence

This is the authority for the current checkpoint. README summarizes it;
ROADMAP contains work order; OVERVIEW contains technical contracts. Build-
specific notes retain historical receipts and must not override this page.

## Current checkpoint

The bench radio runs **MAIN 1.65-E00 with head CONTROLLER 1.26-000** (draw-list
executor) and NI7O4 debug at 9600 baud, 1.60 and 1.26 written over the cable on
2026-12-10 (MAIN 3,444 frames, sampled readback 41,984 bytes; head 4,128
writes, checksum acknowledged; disarmed, fault 0). Remote entry is now
qualified from 1.60 (entry utility rebuilt from 1.60 source is byte-identical).
On hardware the APRS side drew but flickered: stock screen rebuilds clear
block +0x008..+0x43F and the sender runs before MAIN's tick
([MAIN-LINK](MAIN-LINK.md#delta-sender-fun_fff8f980)). **MAIN
1.61-E00** (`work/releases/main-1.61/`, `ed70e324…b884`) shortens the four
clears to stop at +0x33F; audit and install-select (MAIN vs 1.60/1.01/1.26/1.14)
passed. Installed the same day (3,444 frames, sampled readback 42,752 bytes,
disarmed, fault 0); live and shadow records then held across 15 s of
sampling with no cleared frames. The owner confirmed calls and the side on the
head, but the full-half invert on a new station was distracting while driving.
**MAIN 1.62-E00** (`work/releases/main-1.62/`, `d2f857e2…51b5`) highlights only
the new callsign line (the own-beacon card inverts only its title); installed
the same day (3,444 frames, sampled readback 42,752 bytes, disarmed, fault 0,
record present). Remote entry qualified through 1.62.
**MAIN 1.63-E00** (`work/releases/main-1.63/`, `335f002b…09ce`, source `e2040e8`):
one APRS list (Beacon now, Auto TX, stations, Settings, Status), five-row
lists without help text, miles/km (miles default), plain `APRS` F3 label and
an About page on the radio's Version page. Host suites and the head
simulator passed; installed the same day (3,447 frames, sampled readback
43,520 bytes, disarmed, fault 0, units mi, F3 `APRS `, home record present).
Owner check: About liked; the list mixed TX controls into Last Heard and the
knob stopped. **MAIN 1.64-E00** (`work/releases/main-1.64/`, `7775eea5…c3d8`,
source `d5384ba`): Last Heard page with AUTO latch and BEACON buttons on the
stock touch zones 1D:0A / 1D:0C, knob restored, Settings/Status behind Menu.
Host suites and the head simulator passed; installed the same day (3,452
frames, sampled readback, disarmed, fault 0). Remote entry qualified through
1.64. The button touch zones are simulator-proven only: the bench head has no
touch, so they need the truck or a repaired ribbon.
**MAIN 1.65-E00** (`work/releases/main-1.65/`, `ea6f0300…c055`): distances
follow the radio's Units > Altitude/Distance (`138FB`, live `01` ft/mi) and
the Distance row is gone; installed the same day (sampled readback, disarmed,
fault 0). Native MENU integration is mapped, not built: [MENU-NATIVE](MENU-NATIVE.md).

Before that, its front keys (MENU/HOME/DR/QUICK) and touch produced no events
at 0x12046 while the dial, GPS and mic keys worked. Restoring the stock head
(pinned 1.59 package, 4,122 writes, identity 1.21-000) did not change it, so
the fault is hardware: suspected front-panel ribbon from an earlier teardown.
Touch and front keys are still dead; the owner drives the radio from the mic.
On 2026-12-08 the radio was found on MAIN 1.36-E00
(NI7O2), installed to 1.58 from physical QUICK with the native writer, then
to 1.59 over the cable with `--enter-with`. Each write: 3,415 frames and the
closing sum acknowledged, 0 protected blocks, readback matched 34,560 bytes,
disarmed and fault-free after reboot. APRS opens from F3. 1.59 artifact
sha256 `ad386fb7…e467` (`work/releases/main-1.59/`).

The 1.58 MAIN plus 1.25 head pair (panel layout, Menu/OK/Apply controls) was
installed on the truck radio on 2026-12-05 with both native tools. On
2026-12-08 the bench radio's head went from stock 1.21 to 1.25 over the cable
(`--enter-with` from 1.59): 4,129 writes and the checksum acknowledged,
identity 1.59-E00 / 1.25-000, disarmed and fault-free after. Head bytes are
identical to the truck's 1.25; package sha256 `0c453e87…1626`
(`work/releases/panel-1.59/`). The previous MAIN 1.57 and head 1.24 pair is pinned as the rollback
([rollback](../docs/INSTALL.md#rollback)). The individual confirmation and
Back paths still need a recorded panel test.

**Candidate MAIN 1.60-E00 (built 2026-12-09, not installed):** owner drive
feedback on 1.59. Adds the Monitor default page (status plus the newest three
stations) and moves settings to Menu → Station setup. The counter dashboard
becomes Status details. F3 shows **APRS!** while a due beacon waits on TX band
or frequency. Fault recovery: ARM or DISARM clears a latched fault once the
TX path is idle, and the page labels it "CLEAR FAULT + ARM". Key and route
timeouts with AUTO armed retry after 60 s, at most three an hour. Faults
taken while keyed stay latched. MAIN only; head stays 1.25. Host suites,
clean build, audit and install-select passed (MAIN selected against 1.59 /
1.01 / 1.25 / 1.14). The current MAIN artifact is the APRS-side build below
(`work/releases/main-1.60/`, `ed99281f…8930`, source `c017a71`); earlier 1.60
images were never installed and are superseded.
Not yet checked on the head: Monitor layout, the `!` glyph in the label,
menu paths. Still open from the same drive: an automatic burst drops the
page to home (likely stock's TX-time pop; unconfirmed).

**Candidate APRS side: MAIN 1.60-E00 + head 1.26-000 (built 2026-12-10, not
installed).** Adds the APRS side on dual-watch home and the draw-list head
([APRS-UI](APRS-UI.md#aprs-side), [HEAD-UI](HEAD-UI.md)). MAIN also keeps the
1.60 Monitor, `APRS!` badge and fault recovery above. Evidence is host and
simulation only: all host suites pass; the packed head runs through the real
head receive, publish and paint code in Unicorn, matching the 1.25 panel
pixel-for-pixel on six page kinds, drawing six home states on the correct
half, and falling back to stock on a corrupt record. MAIN audit clean,
private RAM 3,800/4,096 B; head cave 804/936 B, boot and trailer identical.
Install-select picks MAIN against 1.59 / 1.01 / 1.25 / 1.14, then CONTROLLER.
Two independent reviews (safety, operator behaviour) were fixed in
`c017a71`: the side needs head 1.26+, ROUTE faults no longer auto-retry,
clock-fault commands drop, own-beacon detection names the real digipeater.
Artifacts from `c017a71` (`BUILD-INFO` in each folder):
`work/releases/aprs-side-1.60/` (package `378b8329…eb69`, head image
`247edd2a…2dc3`) and `work/releases/main-1.60/` (MAIN only, `ed99281f…8930`).

Before flashing, on the current 1.59 and read-only: capture the block tail
at home while switching dual-watch, tuning B, opening menus and the scope.
`python3 tools/dbg.py capture -r 0xfd4:256 -r 0xce9:1 -r 0xcfc:1 --every 0.5
-n 240 -o work/aprs-side/tail-1.59.log`. It must stay all zero; any stock
write there means do not flash. Not yet seen on hardware: the APRS side
itself, tap-to-open, event inversion, font fit, and RX on band B (absent).

**Foreground hang, 1.58 (2026-12-08):** the MAIN watchdog is off at runtime
(TCSR `18`, TCNT static). A 2.32 s unkeyed main-loop hang did not reset the
radio. An owner-authorized keyed hang (144.390, low power, dummy load) held
the main loop 3.22 s with no reset; the stock TX path (`12422`=`C0`) and
request (`11FF0`=`40`) were unchanged afterwards, and the module's release
cleared them. RAM evidence only; the RF indicator was not recorded. Receipts:
`work/hangtest/20261208-*`.

**Dead-man, 1.59 (2026-12-08):** an unkeyed 2.32 s hang did not reset; the
CMT0 IRQ measured it as 2330 ms, so the IRQ runs through a foreground hang.
An owner-authorized keyed 11-unit hang (144.390, low, dummy load) ended in a
reset: 4.51 s silent including boot, back on 1.59 at 3.3 s uptime, disarmed,
fault-free, TX path `00`. How fast RF dropped at the reset was not recorded.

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
- A main-loop hang while keyed holds TX on 1.58 and earlier. 1.59 resets
  MAIN after 1 s keyed without a foreground pass (bench, above). Solved for
  foreground hangs; a hang with interrupts masked is not covered.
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
