# Owner operation, installation and recovery

This build is an owner-operated prototype, not a universal firmware package.
Read [current limits](../notes/STATUS.md) and [build/configuration](BUILD.md).
Source publication supplies no ready-to-flash Icom image.

## Normal operation

1. On normal home, find **F3**, then its last **APRS** slot. An assigned stock
   function wins; we only claim the observed blank slot.
2. The APRS dashboard shows state, GPS/locator, pending reason/countdown,
   local TX age, RX health and the latest callsign. Menu opens the APRS
   action list. Use the dial or Up/Down to navigate and Back to return.
3. QUICK performs its displayed **ARM TX** or **DISARM TX** command. Entry
   never arms. Holding QUICK does not repeatedly toggle.
4. Back exits without changing arming. Reboot disarms. An already active bounded
   frame may finish after disarm; disarm cancels an unsent pending opportunity.
5. GPS, correct channel, voice/resource ownership and both-band busy gates all
   apply. A due beacon waits; it never forces TX through an inhibition. Local
   TX count is not reception or network-delivery confirmation.

The action list has Beacon Now, Last Heard and Settings. Settings edits are
applied or saved through their respective commands. The current build uses
144.390 MHz and receives on VFO A.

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
on the bench radio. The Icom EXE is only the source of stock bytes; it is not run.

Pass `--port` if your cable is not the default in `tools/update_probe.py`.
Pin the artifact hash and preview the selection first. A dry run only sends the
identity query and must report `selected: MAIN` and `protected_blocks_sent: 0`.

```sh
candidate=work/patcher/platform-integrated-1.58.exe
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
disarmed, with no RAM module loaded (`dbg.py unload`). The staged RAM entry
utility (`target/modules/build/update-entry.bin`) switches to the stock update
listener without physical QUICK:

```sh
python3 tools/update_main.py write "$candidate" --expect-sha256 "$expected" \
    --enter-with target/modules/build/update-entry.bin
python3 tools/dbg.py ping
python3 tools/update_main.py readback "$candidate"        # --full for all 1 MiB
```

If the head is not stock, pass `--from-head <installed CONTROLLER version>`.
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
but that path is no longer recommended for normal installs.

## Rollback

Keep the previous MAIN and head artifacts with their `SHA256SUMS` until the new
build passes its checks. Roll back in reverse order: install the previous
MAIN-only artifact with `--from-head <current head>`, then the previous head
artifact. Each step uses the same identity checks as an upgrade; the trigger
must differ from what is installed. Saved APRS settings live in a private
data-flash journal that older builds ignore and do not erase.

## After reboot

Read `dbg.py ping` and `combined.py status`; expect the chosen trigger,
RUN1 revision 4, no faults, and **disarmed**. Verify APRS entry, QUICK displayed
commands, Back/reentry, GPS validity, RX and state across a bounded burst only
with the owner's TX authorization and dummy-load setup. Save evidence under
`work/`, never git. See the [roadmap acceptance matrix](../notes/ROADMAP.md).

Perform the no-write recovery drill in physical QUICK update mode with
`python3 tools/update_probe.py`. Record the identities and verify that normal
debug returns after reboot. The [status note](../notes/STATUS.md) tracks the
releases that have passed this drill.

## Stock restore and limits

MAIN stock restore through the unmodified official updater and the resident
boot server has hardware proof; keep that path as the recovery fallback
until a native stock restore is separately demonstrated: [boot block](../notes/BOOT-BLOCK.md) and
[updater protocol](../notes/UPDATER.md). Keep the original supported updater,
use its owner-driven update procedure and confirm its MAIN version/identity
after restoring. This does not qualify every power-loss failure scenario.

CONTROLLER restore is **not qualified**. Hardware pads/ROM recovery research
is evidence, not an instruction to erase or write the head. No new
CONTROLLER feature is allowed to rely on assumed recovery.
