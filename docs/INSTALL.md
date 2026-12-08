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
backup privately and keep the unmodified official updater available. One
process owns serial at a time; one Wine updater at a time. Close coordinated
debug clients before the owner starts the updater.

Never patch/write `0xFFFFBF00+`, the boot block, descriptor/signature or boot
version strings, or stock EEPROM. The [current native Linux procedure
and rollback](PLATFORM-VALIDATION.md#confirmation-key-bench-build) cover MAIN
and CONTROLLER. Use the physical QUICK path below for a MAIN fallback.

## Owner flash

- Read installed MAIN version before leaving normal operation:
  `python3 tools/dbg.py --baud 9600 peek 0xFFF00480 8`.
- Verify the new trigger differs, independent audit passes, and installer CPU
  selection is MAIN for the radio identity. A successful build alone is not
  this check.
- Owner turns the radio off and enters update mode with **QUICK + power**.
  Use the stock update procedure and the correct DATA-jack serial cable.
- Launch the exact reviewed local artifact; on the owner's Linux bench:

```sh
WINEPREFIX="$HOME/.wine-rtsystems" wine work/releases/panel-1.58/platform-main-1.58.exe
```

The Wine prefix and COM mapping are specific to the owner's bench. Select
the correct COM port and perform the update and reboot.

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

MAIN stock restore through the original updater/boot server has historical
hardware proof: [boot block](../notes/BOOT-BLOCK.md) and
[install path](../notes/INSTALL-PATH.md). Keep the original supported updater,
use its owner-driven update procedure and confirm its MAIN version/identity
after restoring. This does not qualify every power-loss failure scenario.

CONTROLLER restore is **not qualified**. Hardware pads/ROM recovery research
is evidence, not an instruction to erase or write the head. No new
CONTROLLER feature is allowed to rely on assumed recovery.
