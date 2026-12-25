# Owner operation, installation and recovery

This build is an owner-operated prototype, not a universal firmware package.
Read [build/configuration](BUILD.md) and the open checks in the [roadmap](../notes/ROADMAP.md).
Source publication supplies no ready-to-flash Icom image.

## Normal operation

Configure your station in MENU > APRS before arming AUTO or sending a beacon.
The source defaults are the placeholder **NOCALL-0** with an empty comment;
arm and TX require configured station settings.

Start in dual watch with an idle FM
memory or VFO focused. Press **F-3 → APRS** to start APRS on that
side. Its dial cycles three channels. The opposite dial stays stock.
Tap the focused APRS half for Last Heard, AUTO and BEACON. Back returns
to dual watch with APRS still running. Press APRS again on that side
to exit and restore the previous memory or VFO.

Boot, exit, moving sides and changing channels disarm AUTO. QUICK acts
on the displayed selection and can arm AUTO or send a beacon. Only the
built-in 144.390 MHz channel supports these requests. A pending beacon
waits for the stock TX selector, GPS, channel and resource gates. Local
frame counts alone cannot establish RF reception or network delivery.

## Build before touching the radio

Complete the [candidate checks](BUILD.md). Preserve the owner's codeplug/settings
backup privately and keep the unmodified official updater for stock recovery.
One process owns the serial port at a time. Close debug clients, watches and
any other updater before installing.

Never patch/write `0xFFFFBF00+`, the boot block, descriptor/signature or boot
version strings, or stock EEPROM.

## Install with the native installer (recommended)

Use `tools/update_main.py` for MAIN and `tools/update_head.py` for the head.
They run on Linux with no Wine or Windows, refuse unselected or protected
writes, send only changed app blocks, and verify every frame acknowledgment and
the closing image sum. Both native writers have installed MAIN and CONTROLLER
on hardware. The Icom EXE is only the source of stock bytes; it is not run.

Pass `--port` if your cable is not the default in `tools/update_probe.py`.
Pin the artifact hash and preview the selection first. A dry run only sends the
identity query and must report `selected: MAIN` and `protected_blocks_sent: 0`.

```sh
candidate=work/patcher/platform-integrated-COMMIT.exe
expected=$(sha256sum "$candidate" | cut -d' ' -f1)   # record this receipt
python3 tools/update_main.py dry-run "$candidate" --expect-sha256 "$expected"
```

**First install from stock:** the radio has no debug link yet. Power off,
then power on holding **QUICK** to enter update mode, connect the DATA-jack
cable, and write:

```sh
python3 tools/update_main.py write "$candidate" --expect-sha256 "$expected"
```

**Upgrading a radio already running this firmware:** leave it at Home,
disarmed, with no RAM module loaded. A `--companion` build
starts a link module at boot: remove it with
`python3 tools/link0.py unload --image <that build's autoload/link4flash.bin>`
(`autoload/link4.bin` for builds before the link code moved to flash)
(for 1.93 to 1.99, whose link ran from MAIN flash, enter with physical QUICK
instead). This also stops the DTC and SCI4 (`dbg.py unload` only for other modules).
The staged RAM entry utility (`target/modules/build/update-entry.bin`, the
message-aware build) switches to
the stock update listener without physical QUICK:

```sh
python3 tools/update_main.py write "$candidate" --expect-sha256 "$expected" \
    --enter-with target/modules/build/update-entry.bin
python3 tools/dbg.py ping
python3 tools/update_main.py readback "$candidate"        # --full for all 1 MiB
```

If the head is not stock, pass `--from-head <installed CONTROLLER version>`.
For a no-write remote round trip, use
`python3 tools/update_main.py check-entry target/modules/build/update-entry.bin --from-head <installed CONTROLLER version>`.
This checks the remote entry path. Entry also requires an installed platform
with a known entry receipt and the message-aware utility
([gate](../notes/UPDATER.md#entering-update-mode-without-quick)). The
physical QUICK drill below also tests the power-on key path.
The transfer takes several minutes. If it is interrupted, the radio falls back
to the resident boot server; recover as described under stock restore below.

**Head (CONTROLLER) builds** install after MAIN readback passes, with the same
entry utility. Update MAIN first, then the head:

```sh
python3 tools/update_head.py "$head_candidate" --expect-sha256 "$head_expected" \
    --from-head <installed CONTROLLER version> \
    --enter-with target/modules/build/update-entry.bin --write
```

Without `--write` it traces the handshake and stops after the loader length
echo. The official Icom updater can still install a patched artifact under Wine,
but that path is no longer recommended for normal installs. **Never use it to go
from one `5100-E00` build to another:** it sees equal MAIN versions, skips MAIN
and picks the head instead, replacing a custom head with the stock one inside
the artifact. Restoring stock with the official E8 updater still selects MAIN.

## Rollback

Keep the previous MAIN and head artifacts with their `SHA256SUMS` until the new
build passes its checks. Roll back in reverse order: install the previous
MAIN-only artifact with `--from-head <current head>`, then the previous head
artifact. Each step uses the same identity checks as an upgrade. A head's
trigger must differ from what is installed; MAIN's need not. Saved APRS settings live in a private
data-flash journal that older builds ignore and do not erase.

## After reboot

Read `dbg.py ping` and `combined.py status`; expect the candidate's build name,
RUN1 revision 4, no faults, and **disarmed**. Verify APRS entry, QUICK displayed
commands, Back/reentry, GPS validity, RX and state across a bounded burst only
with the owner's TX authorization and dummy-load setup. Save evidence under
`work/`, never git. See the [release checks](../notes/ROADMAP.md#release-checks).

Perform the no-write recovery drill in physical QUICK update mode with
`python3 tools/update_probe.py`. Record the identities and verify that normal
debug returns after reboot.

## Stock restore and limits

MAIN stock restore through the unmodified official updater and the resident
boot server has hardware proof; keep that path as the recovery fallback
until a native stock restore is separately demonstrated: [boot block](../notes/BOOT-BLOCK.md) and
[updater protocol](../notes/UPDATER.md). Keep the original supported updater,
use its owner-driven update procedure and confirm its MAIN version/identity
after restoring. This does not qualify every power-loss failure scenario.

CONTROLLER restore is **not qualified as a repeatable procedure**. The owner
has confirmed a prior head recovery; that report does not establish the
debug-board under-reset path or a documented restore here. Hardware pads/ROM
recovery research is evidence, not an instruction to erase or write the head.
No new CONTROLLER feature is allowed to rely on assumed recovery.
