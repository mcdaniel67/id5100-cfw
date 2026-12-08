# Staged APRS settings updates

The owner tried 1.44 and reported that the UI felt decent and appeared functional
with station settings unchanged. 1.43 remains the preserved rollback.
Vendor-containing binaries stay out of GitHub.

| Stage | Local artifact | Purpose |
|---|---|---|
| Rollback | `work/releases/known-good-1.43/platform-integrated-1.43.exe` | Preserved accepted baseline |
| First | `work/releases/ui-1.44/platform-integrated-1.44.exe` | Full settings UI, RAM apply, Beacon Now; no storage backend linked |
| Second | `work/releases/storage-1.45/platform-integrated-1.45.exe` | Same UI plus opt-in private settings journal |

The rollback SHA-256 is
`ff1550d2ebe5c9ce7d6a9d3d397a13e6fcbce5211f1b0c71cd113dd78f4ad389`.
Each candidate directory holds a receipt, matching build/symbols, manifest and
independent audit. Keep these binaries unchanged once handed to the owner.
Returning to 1.43 does not restore RAM settings or erase private data-flash
records; it ignores the new settings implementation.

## First: UI and RAM qualification

Owner enters QUICK+power update mode, then runs:

```sh
WINEPREFIX=/home/kyle/.wine-rtsystems wine work/releases/ui-1.44/platform-integrated-1.44.exe
```

After reboot verify debug ping/version and boot-disarmed state. Open APRS with
F3's blank final slot, then MENU. QUICK selects actions; dials navigate. Check
Back/cancel, edit and Apply RAM while disarmed; confirm changes reset on reboot.
In text fields left dial moves the cursor, right dial changes characters, MENU
accepts, Back cancels. Check stock overlays and home navigation. Beacon Now
must remain disarmed and wait for normal GPS/channel/resource gates. A real TX
test needs the owner's go-ahead and dummy load first.

## Second: persistent settings qualification

Only after the UI is accepted, flash the storage candidate using the same
command with `storage-1.45/platform-integrated-1.45.exe`. First Save is an
unqualified hardware test: use a dummy load, disarm AUTO, wait for idle, then
Save & apply. Verify readback and reboot survival before RF testing. Do not
interrupt an initial Save deliberately. Qualify power-loss handling separately
on a bench fixture; see [storage limitations](../notes/SETTINGS-STORAGE.md).
No stock EEPROM addresses are used; unknown occupied data-flash blocks fail
closed. Failure must preserve old active settings and leave TX inhibited if
FCU cleanup fails. Boot never restores AUTO armed state.

## Binary backout

Enter QUICK+power update mode and run:

```sh
WINEPREFIX=/home/kyle/.wine-rtsystems wine work/releases/known-good-1.43/platform-integrated-1.43.exe
```

Installer MAIN selection is checked offline for both upgrade and downgrade.
Its identity check uses measured MAIN plus stock other-CPU identities, not a
fresh full-device identity. After any flash run `dbg.py ping`; the no-write
QUICK recovery probe remains an owner-deferred acceptance item. Settings edits, RAM apply and FCU persistence qualification remain pending
on hardware.

## 1.46 GPS startup fix

Use `work/releases/ui-1.46/platform-integrated-1.46.exe` for the next UI-only
bench test. After the stock audio route is ready, the runner builds the packet
from one coherent live GPS snapshot. Loss of that snapshot releases PTT and
returns to normal channel access with the beacon still due. The earlier 1.45
persistence candidate predates this fix. The preserved 1.43 updater still
selects MAIN for backout from 1.46.

## 1.47 persistence candidate

`work/releases/storage-1.47/platform-integrated-1.47.exe` combines the 1.46
GPS startup fix with the private journal and supersedes 1.45. With AUTO
disarmed and the radio idle, use **Save & apply**, then reboot and confirm
the value survived. The first save is still a hardware bench test.
Offline installer selection confirms MAIN for backout to both 1.46 and 1.43.

## 1.49 and 1.50 validation order

1. Flash `work/releases/ui-1.49/platform-integrated-1.49.exe`. Confirm the
   F3 APRS button opens and reopens in dual VFO, single A and single B.
   Leave AUTO disarmed. Let RX collect packets and check
   **APRS → MENU → Last Heard**, scrolling and QUICK details.
2. Flash `work/releases/storage-1.50/platform-integrated-1.50.exe`.
   With a dummy load and AUTO disarmed, change the interval, choose
   **Save & apply**, and wait for Saved. If it fails, capture
   `python3 tools/combined.py status` before rebooting. If it succeeds,
   reboot and check the saved interval and disarmed state.
3. Use 1.49 to back out the storage build, or use the preserved 1.43 for
   the original known-good baseline. Offline installer selection confirms MAIN.

Both builds retain the 1.46 GPS startup fix. The head title still uses
Version. See the [reusable APRS page design](../notes/HEAD-UI.md) for the
separate display work.

## 1.51 dual VFO B follow-up

The owner confirmed 1.49 opens in single A, single B and dual A. 1.51 also
accepts class 04 on a matching F3 home screen, with stock action and stack
guards intact. Dual B still needs a radio test. A pending beacon now shows
TX BAND if the stock TX selection differs from the configured APRS TX band.
To test on B, select B in Station settings, apply it, tune B to 144.390 FM
and use a dummy load. The RX data band remains A.

## 1.52 Up and Down

`work/releases/storage-1.52/platform-integrated-1.52.exe` adds the captured
Up/Down controls to APRS lists and value editing. Test both keys and the
dials in Actions, Station settings and Last Heard. Also verify the stored
60-second interval and dual-B APRS entry. The 1.50 persistence updater
remains staged for backout.

## 1.53 station distance and bearing

`work/releases/storage-1.53/platform-integrated-1.53.exe` adds range and
true bearing to Last Heard details and removes the Defaults action.
With AUTO disarmed, receive a station position packet on an antenna and
open its details with QUICK. Check the range and bearing against a known
station. A packet without a supported position shows "No packet position";
a positioned packet without a local fix shows "GPS wait". The 1.52
updater remains available for backout.

## 1.54 daily-driver candidate

`work/releases/storage-1.54/platform-integrated-1.54.exe` includes 1.53
station range/bearing, the armed home badge, a blank status options row
and mic PTT priority. The stock mic latch blocks a new APRS burst. If PTT
arrives during key-up or a burst, APRS stops its modulation and yields
the shared request until stock releases TX. RX waits for full release
before resuming. Background A/B selection is still gated.

1. After flashing, verify disarmed boot, saved interval and APRS entry.
2. On a dummy load, with the APRS band selected on 144.390 FM and a GPS fix,
   hold voice PTT across a due beacon. APRS must wait. Release PTT and
   confirm one completed local frame and RX resume. If you can catch the
   start of a second beacon, try voice PTT during the burst and verify
   voice takes over and APRS does not count a cut-off packet as sent.
3. On an antenna, verify one current-build packet through an independent
   receiver/iGate. Then do a short drive and check GPS recovery, beacon
   cadence and Last Heard. Leave the configured APRS VFO selected.
4. If anything regresses, back out to 1.52 or the preserved 1.43.
