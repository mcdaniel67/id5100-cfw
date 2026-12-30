# SETTINGS-STORAGE — MAIN CPU ↔ M24M02 persistence

What the MAIN (RX600) firmware does with the settings EEPROM: the bit-banged
I²C, the transaction layer, the offsets it provably touches, the version tag and
the defaults path. Static evidence only — no radio, no dump.

Reproduce:

```sh
python3 tools/settings/eeprom_map.py --image work/images/M_app.bin \
                                     --listing work/rx/M_app.lst
```

**No free byte range is claimed here.** Everything below is either a constant a
real instruction references, or a range whose size comes from the driver call
that reads it. Anything else — including gaps *between* referenced ranges — is
unknown until a raw dump (§7).

---

## Private APRS store (installed; one hardware save verified)

`target/settings/` deliberately leaves the stock EEPROM described below alone.
The opt-in RX610 data-flash backend uses DB2/DB3 only (`0x00104000` and
`0x00106000`, separate 8 KiB erase blocks). A 128-byte schema-1 record has
explicit byte order, sequence, CRC and an eight-byte commit written last.
CRC-covered byte 92 holds the trial Home key. Zero means F-3 position 5,
1 through 14 count from F-1 position 1 across each page, and larger values
fall back to zero. Earlier records have zero here.
The optional swap build reads byte 93. Zero selects the F-1/3 preset,
1 through 14 select an explicit pin and 15 restores stock order with APRS
on F-3/5. Other values fall back to stock order. The swap build preserves
byte 92 on save. This keeps a legacy blank-only preference from displacing
a stock function. Swaps activate at restart. Saving with older builds clears
byte 93.
The old slot remains valid until the replacement verifies; AUTO state is never
saved. Unknown occupied blocks are refused, not erased. RAM-only builds do not
link this backend.

Save requires disarmed/idle state and RX stop acknowledgment. The asynchronous
backend checks FCU ownership, bounds and deadlines, restores borrowed registers
and blocks TX on unrecoverable cleanup. Boot reads records without programming.
Host tests model every record-byte power cut, corruption, wrap, ownership and
commit-before-apply. These do not qualify real flash timing or ownership.
A torn first eight-byte header can leave an unrecognized slot: old settings
remain readable but a later Save conservatively refuses that block until bench
repair. Erased data-flash reads are unspecified; record validation rejects
invalid contents.

Hardware: on 1.47 edits did not persist. 1.50 skips the erase when the FCU
reports the block blank, restores read mode after the blank check and verifies
access-enable bits first. A failed transaction records the stage and
FSTATR0/FSTATR1/FASTAT at `0x1CBC0` (`DFL1`, eight bytes); read it with
`tools/combined.py status` before rebooting. A 60-second interval has since
survived a reboot. Other fields, corrupted slots and interrupted writes are
not hardware-tested.

To test a save: dummy load, AUTO disarmed, radio idle, then **Save & apply**
and wait for Saved; reboot and confirm the value and disarmed state. Do not
interrupt a save deliberately on the radio; qualify power loss on a bench
fixture. Older builds ignore the journal and do not erase it.

## 1. Hardware

| item | value | evidence |
|---|---|---|
| part | `M24M02-DRMN6TP` (IC301), 2 Mbit = **256 KiB** | service manual parts list |
| bus | I²C, **bit-banged** (no RIIC use anywhere in MAIN) | `notes/FIRMWARE-ARCH.md` |
| data | `ESIO` = **P56** → port 5, bit 6 | manual pin table |
| clock | `ECK` = **P57** → port 5, bit 7 | manual pin table |
| registers | `DDR5` `0x8C005`, `DR5` `0x8C025`, `PORT5` `0x8C045` | RX610 manual, `notes/FIRMWARE-ARCH.md` |

## 2. Bit-bang primitives (proof — addresses in the decrypted image)

Each is a tiny leaf routine; delays are literal `NOP` runs (10–19).

| address | role | what it does |
|---|---|---|
| `0xFFF0180D` | **start** | reads `DR5`, drives SDA low (`BCLR #6`), sets `DDR5` bit 6 |
| `0xFFF01A42` | **send byte** | `SHLL #1` + `BTST #8` per bit; high bit → release SDA (`BCLR #6,DDR`), low bit → drive it low |
| `0xFFF01B74` | **receive byte** | 8 iterations: `SHLL #1`, sample `PORT5` bit 6 (`0x8C045 & 0x40`), then write `DR5 = 0` (clock low) |
| `0xFFF018AB`, `0xFFF01926` | **stop / restart** | drive SDA low, toggle direction to generate the edge |
| `0xFFF019B8` | **NACK + stop** | used to end a read transfer |

Bit 6 = data (`P56`), bit 7 = clock (`P57`). Note that the primitives write the
**whole** `DR5` byte (`MOV.B R5,[R4]`, `DAT_0008C025 = 0`), so clock low is a
side effect of those writes while `DDR5` bit 7 stays 0 (released, pulled up).
Reading needs `PORT5`, not `DR5` — see `0xFFF01B74`. *Inference: the exact
release edge is spread across the callers rather than isolated in one helper.*

## 3. Transaction layer (proof)

Two entry points, both `(address, buffer, length)`:

| address | role |
|---|---|
| `0xFFF1F024` | **write** |
| `0xFFF1F08C` | **read** |

Write path, as disassembled:

```
control = 0xA0 | ((addr >> 15) & 0x06)      ; A2..A0 block bits from address bits 16:15
start; send control; ack-check
send (addr & 0xFFFF) as two bytes, low byte first  (FUN_FFF1F0F2)
for each byte in buffer: send; ack-check; retry on NACK
stop / restart as needed
```

Read path mirrors it with `0xA1` after a repeated start, NACK on the final byte.

- **Addressing:** the M24M02 is 2 Mbit, so 18 address bits are needed. Bits
  `16:15` ride in the control byte and the low 16 bits are sent on the wire —
  the standard "block select" scheme for this family. **The wire order observed
  in the disassembly is low byte then high byte**; that is worth confirming on a
  bus capture, because it is not the order most EEPROM datasheets show.
- **Verification:** `FUN_FFF1F10A` is a `memcmp`; the save path uses it to
  read back each page and compare (§5).

## 4. What the firmware actually touches (proof — constant references only)

From the listing scan; each offset has at least one instruction that adds it to
a register, and the length comes from the `R3` argument at the driver call.

| EEPROM offset | length | read/write sites | role |
|---|---|---|---|
| `0x3FB20` | `0x0A` | `0xFFF1F593` r, `0xFFF1F613` w | small record |
| `0x3FB2A` | `0x0B` | `0xFFF1F5A3` r, `0xFFF1F632` w | small record |
| `0x3FB40` | 1 | `0xFFF1F17A` r, `0xFFF1F190` w | byte flag |
| `0x3FB41` | 2 | `0xFFF1F13E` r, `0xFFF1F165` w | 16-bit value |
| `0x3FB43` | 1 | `0xFFF1F1A8` r, `0xFFF1F1C4` w | byte flag (loaded into RAM `0xACFC` at boot) |
| `0x3FB44` | 1 | `0xFFF1F1DA` r, `0xFFF1F1F6` w | byte flag |
| `0x3FB50`, `0x3FB55`, `0x3FB57`, `0x3FB58`, `0x3FB59` | 1 each | `0xFFF1F38x`–`0xFFF1F43x` | byte flags/options |
| `0x3FB60` | `0x10` | `0xFFF1F264`, `0xFFF1F2C5`, `0xFFF1F345` | 16-byte block |
| `0x3FB70` | `0x10` | `0xFFF1F23F` r, `0xFFF1F4E9` w | **version tag** (§5) |
| `0x3FB80` | **`0x24C`** | `0xFFF02683`, `0xFFF0283D`, `0xFFF1F501`, `0xFFF1F52E` | **settings block** |
| `0x3FE80` | `0x80` | `0xFFF0D2CC`, `0xFFF0D871`, `0xFFF1F453`, `0xFFF1F463` | table written from flash defaults |
| `0x3FE84`, `0x3FE87`, `0x3FE88`, `0x3FE8C` | 1–4 | `0xFFF0D87x`–`0xFFF0D8Ex` | fields inside the `0x3FE80` table |
| `0x3FFDB`, `0x3FFFF` | 1 | `0xFFF91FB0`, `0xFFF935A0`, `0xFFF96E66`, `0xFFF96F26` | last-byte / marker reads |

Arithmetic worth stating: `0x3FB80 + 0x24C = 0x3FDCC`, which ends **before**
`0x3FE80`, so those two referenced regions do not overlap. That is a fact about
the references, **not** a licence to claim `0x3FDCC–0x3FE80` as free — nothing
here shows it is unused.

## 5. Version tag and the defaults path (proof)

**Version tag.** `FUN_FFF1F23A` reads 16 bytes at EEPROM `0x3FB70` and compares
them with the string in flash at `0xFFFC9A33`:

```
"DX3484 V0.20    "        ; 16 bytes, space-padded
```

`FUN_FFF1F4D8` (settings load) is:

```
if (version_tag_mismatch) {
    FUN_FFF02639();                       // install defaults
    write(0x3FB70, "DX3484 V0.20    ", 16);
    FUN_FFF1F461();                       // write the 0x3FE80 table
}
read(0x3FB80, 0x290, 0x24C);              // settings block -> RAM 0x290
flag = read_byte(0x3FB43) >> 7 -> RAM 0xACFC
```

**Defaults.** `FUN_FFF02639` copies `0x24C` bytes from **flash `0xFFF9E29C`**
into RAM `0x290` and then writes that buffer to EEPROM `0x3FB80`. So the
firmware ships a complete default settings block — that is the best structural
reference we have for the block's contents:

```
head: 78 83 89 8a 4d 4d 32 32 9e a3 53 55 2e 30 00 00
      x  .  .  .  M  M  2  2  .  .  S  U  .  0
      155 distinct byte values in 588 bytes -> structured, not padding
```

The block is clearly packed binary with embedded ASCII fragments (`MM22`,
`SU.0`). Its field layout is **not** decoded here.

**Save path.** `FUN_FFF1F523` writes the `0x24C` block to EEPROM `0x3FB80` in
`0x10`-byte pages and **reads each page back and compares** (`FUN_FFF1F10A`),
retrying on mismatch. No additive or CRC checksum over the block was found;
integrity rests on the write-verify loop plus the version tag.

## 6. Proof / inference / unknown

| claim | status |
|---|---|
| P56/P57 = port 5 bits 6/7, bit-banged, registers at `0x8C005`/`0x8C025` | **proof** (manual + primitives) |
| start / send-bit / receive / stop primitives at the addresses in §2 | **proof** (disassembly) |
| write/read drivers at `0xFFF1F024` / `0xFFF1F08C`, block bits from `addr>>15` | **proof** |
| settings block = `0x3FB80`, length `0x24C` | **proof** (call site) |
| version tag = `"DX3484 V0.20    "` at `0x3FB70` | **proof** |
| defaults shipped at flash `0xFFF9E29C` | **proof** |
| integrity = page write-verify + tag, no checksum | **strong inference** (nothing found in a targeted sweep; not exhaustive) |
| wire address byte order is low-then-high | **observed**, needs bus confirmation |
| the `0x24C` block's field layout | **unknown** |
| which of the small `0x3FBxx` records the controller/UI settings use | **unknown** |

## 7. Exact raw-dump questions

A full **256 KiB** dump of IC301 would settle these; each question is phrased
so it has a checkable answer.

1. **Version tag on this unit.** Read `0x3FB70..0x3FB7F`. Does it equal
   `"DX3484 V0.20    "`? A different string means the factory image is a
   different format revision and the `0x24C` layout must be re-derived.
2. **Does the settings block match the shipped defaults?** Diff
   `0x3FB80..0x3FDCC` against flash `0xFFF9E29C..0xFFF9E4E7`. Bytes that differ
   are genuinely per-unit (channel data, calibration, flags); bytes that match
   are presumably untouched defaults.
3. **Block boundary map.** Which offsets inside `0x3FB80 + 0x24C` are non-zero
   and non-default? That tells us where the controller's menu settings live
   versus unused tail — the current image shows a 588-byte block but not which
   bytes matter.
4. **The `0x3FE80` table.** Dump `0x3FE80..0x3FEFF` and compare with flash
   `0xFFFBDB83..0xFFFBDC02`. Same question as (2) for that table.
5. **The small records.** Dump `0x3FB20..0x3FB34` and
   `0x3FB40..0x3FB5F`. Do these hold IDs/serials (ASCII or BCD) or flags?
6. **What is unwritten?** Which of the 256 KiB is `0xFF`? That is the only
   *evidence-based* way to identify space, and even then a range only counts as
   free if no computed-pointer access reaches it.
7. **Trailer bytes.** `0x3FFDB` and `0x3FFFF` are read by boot code; confirm
   their values and whether `0x3FFFF` acts as an "EEPROM initialised" marker.

## 8. Why APRS does not use this EEPROM

Nothing here proves free space in the `0x24C` settings block or the
controller-side store, so APRS settings live in the private data-flash journal
above instead. A raw dump (§7) is still the prerequisite for ever writing
stock EEPROM.

## Owner programming data

RT Systems codeplug backups and ICF saves are private owner data, not firmware
images. `tools/codeplug_report.py` and `tools/settings/eeprom_map.py` can inspect
local inputs; keep backups and outputs ignored. A program-data interface does
not imply full flash-read or arbitrary stock EEPROM authority. The mapped
settings/defaults mechanism is not implemented APRS persistence.

### Optional full F-list order

With `--f-layout`, bytes 94–101 store the source position at each destination,
low nibble first. The final high nibble is format 1. The decoder requires
a permutation of 0–14 consistent with the APRS key in byte 93. Otherwise
it reconstructs the single swap. The draft lives in the editor. The boot
copy is at 1C7D0, with pending and verified copies at 1C7F0 and 1C7F8.
Earlier builds discard the full order on a settings rewrite.
