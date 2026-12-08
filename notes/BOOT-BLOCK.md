# MAIN boot block and the recovery rule

Reference evidence; current installation and limits: [STATUS](STATUS.md).

MAIN's top 16 KiB (`0xFFFFC000–0xFFFFFFFF`) is a resident boot block: `Reset`,
an update server, and the FCU flash driver. The stock updater never rewrites
it during an update with matching boot bytes. The instruction traces below
come from the stock images. The physical QUICK identity and earlier stock
restore have hardware evidence. See [native MAIN transfer](PLATFORM-UPDATES.md)
for the erase-table trace and Linux updater.

## Reset decides app vs. boot server

`Reset` (`0xFFFFC633`) sets clocks and module stop, then calls `0xFFFFC622`:
a 9-byte compare of `"Icom Inc\0"` at **`0xFFFFBFF0`** (app area, last bulk
block) against the boot block's copy at `0xFFFFC028`.

- match → jump through `[[0xFFFFBFE8] + 0x7C]` = `0xFFF024D3`, the app entry;
- mismatch → `0xFFFFE019` (port init), `0xFFFFC1BB` (SCI1 init), then
  **`0xFFFFC6D3`, the boot server, which never returns**.

There is no checksum: the signature is the whole "app valid" test.

## Boot server (`0xFFFFC6D3`)

- Sends `FE 00 00 80 FF` + `FE 00 00 0F FD` + `85 FD` once on **SCI1**
  (control-unit link), presumably a "MAIN in update mode" notice. It never
  reads SCI1, so it does not depend on the CONTROLLER.
- Polls **SCI5** (`0x88268`, `TX232`/`RX232`, the RS-232C port the updater is
  on) with a 24-bit shift register:
  - `34 84 04` → `0xFFFFC68E` sends 32 bytes: `X.XX-EXX` (`0xFFFFC031`) then
    `X.XX-XXX` (`0xFFFFC03A`) three times. The `E` passes the updater's region
    check and the placeholder differs from every real version, so the updater
    selects MAIN. Confirmed twice: the real stock EXE under the PTY harness
    (`drive.py --boot-server-identity`) sends `34 84 00`, and on the real radio.
    The `FUN_004085ac` "placeholder guard" therefore does **not** reject. The
    patcher and harness models that raise on a placeholder are wrong.
  - `34 84 00` → `AA`, then `0xFFFFC7D4` → `0xFFFFC463` runs the handshake and
    receives the loader into RAM, then calls **RAM `0x28C`**.
- `0xFFFFC423` compares a received version against `1.20-000`/`1.22-000` read
  from the **app area** (`0xFFF00489`/`0xFFF00492`): a version guard. Patches
  must not move or rewrite those two strings. The install-trigger patches touch
  only `0xFFF00480–0xFFF00487`.

## The running app uses the same flasher

`FUN_fff03ebb` (app) listens on SCI5 using the boot block's own SCI routines
(`0xFFFFC222`/`C2DA`/`C31A`). `34 84 04` → real identity (`0xFFF03DB7`);
`34 84 00` → `AA`, then the same `0xFFFFC7D4`. It is entered only from
`FUN_fff62ec3`, gated by `FUN_fff2608f`, `WDT 0x8802B` bit 7, `0x8C289` and the
controller live-block fields `0x12036`/`0x12037` (`MAIN-LINK.md`). So from a
running app, update entry depends on the app reaching that loop and on the
CONTROLLER's link state. Those gate semantics are not decoded.

## Stock loader (`M_loader.bin`, runs at RAM `0x28C`)

Frames are chain-decoded `FE … FD` on SCI5:

| cmd | handler | effect |
|---|---|---|
| `00` bulk | `0x593` | FCU program (`E8`, `80`, 128 words, `D0`) + read-back verify, ≤999 retries. **No erase.** |
| `08` addressed (`0xFFFFC000–0xFFFFFFFF`) | `0x40C` | compare each block. A latched mismatch at the final block calls the relocated tag-1 erase stub at RAM 0 |
| `01` sum | `0x36E` | 16-bit byte sum of all 1 MiB from `0xFFF00000` → `FB` match / `FA` mismatch |
| `0F` finish | `0x3D2` | `0x8C289 = 0` (if arg≠0), ~2 s delay, WDT reset |

After the final loader byte, FFFFC463 relocates the FCU routines and block
table to RAM. FFFFC5DE calls the tag-0 erase loop at RAM 0x228 before AA.
The loop sweeps 23→0 and erases matching blocks; tag 0 covers the app
through FFFFBFFF and tag 1 covers the resident 16 KiB. The tag-1 stub is
relocated at RAM 0, reached only on a failed final addressed comparison
during the stock transfer. Native write omits the addressed commands.

## Consequences

1. **Interrupted or blank MAIN app → recoverable with the stock updater, CONTROLLER untouched.**
   The signature block `0xFFFFBF00` is the last bulk frame (ascending order).
   The tag-0 erase sweeps from the highest app block downward. After the
   signature has been erased and before it is programmed last, a reset
   enters the resident server. Reset during partial programming of the
   signature block is a separate edge case.
   **Proven on hardware (2026-12-03):** a radio held in the boot server
   (by the failed recovery guard, `BOOT-BLOCK.md`) was restored by the
   unmodified stock E8 updater, which selected MAIN from the placeholder
   identity.
2. **Never patch `0xFFFFC000+`.** A stock loader comparing different
   resident blocks can erase them. The patcher refuses changes there.
3. **A signed app that hangs before `FUN_fff62ec3` has no updater path.** That
   is the one software brick. The fallback is RX610 **boot mode** (MD pins on
   CP317–CP327, `BOOT-BLOCK.md`): ROM code protection 2 blocks reads, not
   erase+program, and the 15-byte ID code is in the stock image at
   `0xFFFFFFA1`. Because we hold the full stock 1 MiB plaintext, MAIN needs no
   dump to restore. Unproven: needs a bench attach, and boot-mode erase may
   also clear data flash.
4. **The cheap PTT+PF3 equivalent** is a guard in the app area: repoint the
   descriptor slot `[0xFFF00400 + 0x7C]` to a tiny cave stub that reads a MAIN
   input at power-on (e.g. `MIC_PTT`, ball G4) and, if held, calls
   `0xFFFFC6D3`; otherwise it jumps to `0xFFF024D3`. Any later patch bug is then
   recoverable from the updater without opening the radio. Implemented in
   `BOOT-BLOCK.md`.

## Updater side (no hardware boot strap)

The EXE imports no `EscapeCommFunction`. DTR/RTS are set through DCB
`fDtrControl`/`fRtsControl` (`FUN_0040ac4c`/`FUN_0040ac28` → `SetCommState`).
States 7/8 open the port with both **disabled**. State `0x0A`
("Boot_Reset_On") **enables both** and waits, and they stay asserted all
session. They are never pulsed, so they are not a reset or mode strap. The
likely role is cable power (inference). Update entry is purely software:
`34 84 04` at 38400 baud on SCI5.

## Open

- Decode the `FUN_fff62ec3` gate (which controller state lets a running app
  listen).
- Whether the updater then also rewrites S/F/D when MAIN reports placeholders.

## Recovery limits carried forward

The P86 reset guard failed: P86 read low without PTT and diverted every boot
to the server. Stock restore recovered the radio. The corresponding manifest
exists only as a historical test fixture; never use it as current recovery.
The rejected scheduler hook FFF63E2A also hung boot and stays stock.

`tools/recovery/verify_dump.py` validates private independent read pairs and
optional stock/option-byte comparisons without device writes. A verified read
is not a restored device. The physical QUICK identity drill is recorded in
STATUS. Head simulation/ROM-loader research does not qualify head restore;
see HEAD-UI. Preserve owner settings privately, not in this repository.
