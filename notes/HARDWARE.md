# Hardware — what the firmware and the service manual identify

Reference evidence; current installation and limits: [STATUS](STATUS.md).

The CPU identities below are now reconciled with the ID-5100 service manual
(`~/Projects/Radio/id5100-ut133-hack/docs/sm.txt`, parts list + port allocation
tables 4-5…4-8). Firmware-side evidence is in `notes/FIRMWARE-ARCH.md` (MAIN)
and `notes/HEAD-UI.md` (controller).

| CPU (updater name) | part | model string | flash window | evidence |
|---|---|---|---|---|
| MAIN | **`R5F56106WNBG`** — Renesas **RX610**, 1 MB flash / 128 KB RAM / 32 KB data flash, 100 MHz, `PLBG0176GA-A` 176-pin LFBGA (sm.txt parts-list line 1901, `IC300 … R5F56106WNBG(DX-3484A-2)`) | `ICOM3484M` | `0x00f00000–0x00ffffff` (1 MB) = `0xFFF00000–0xFFFFFFFF` | ASCII `*-----*Smalight OS for RX600(BIG) Ver3.10 *-----*`; **big-endian-data** RX code (see below); version strings `DX3484 V0.20 / V3.73 / V3.991` |
| CONTROLLER | **`STM32F101VFT6`** — Cortex-M3, 768 KB flash, 100-pin LQFP (sm.txt line 1763, `IC2`) | `ICOM3484F` | `0x08000000–0x080bf81f` (784 416 B) | decrypted offset 0 is a clean Cortex-M vector table: SP `0x20014000`, reset `0x08001009`; ASCII `ICOM INC. (C) 2013`, `Icom HEADSET`, `DX3484 V0.10-000` |
| SUB | **`R4F20102NFA`** — 64-pin, `R4F` 78K0R/RL78-class (sm.txt `IC303`), marked **`U1(EMPTY)`** on this unit | `ICOM3484S` | `0x00000000–0x00017fff` (96 KB) | ASCII `ICOM3484S`, `Icom Inc`, `DX3484 SUB V3.15-E001.01-E00`; 32-bit pointers stepping by `0x1a`; separate loader blob targeting `0x00ffe0fc–0x00ffe5a9` |
| DSP | not identified | `ICOM3484D` | `0x00000000–0x0003ffff` (256 KB) | no ASCII identity; dense 16-bit-looking stream; no loader blob |

## Main-unit support parts (same parts list)

| ref | part | what it is |
|---|---|---|
| IC301 | `M24M02-DRMN6TP` | 2 Mbit I²C EEPROM — settings storage (`ESIO`/`ECK` on P56/P57, bit-banged) |
| IC302 | `S-35390A` | I²C real-time clock (`RTC_SDA`/`RTC_SCL` P36/P35, alarm `RTC_IRQ` P34) |
| IC304 | `RMLV0416EGBG-4S2` | 256K×16 asynchronous SRAM — MAIN CPU external bus (BSC) |
| EP13 | `GPS-123B-077` | GPS module; **UART and reset/power are wired to CONTROLLER IC2**, not to MAIN |
| IC110/IC103 | — | audio switch / audio processor in the analog transmit path |

## Notes

- **MAIN is big-endian-data RX** (`MDE = 1`, hence `RX600(BIG)` in the OS
  banner). Instructions stay little-endian, but each 32-bit instruction word is
  byte-reversed in the image; data is plain big-endian. Consequence for
  analysis: the correct Ghidra language is `RX:BE:32:RXv2`, which needs the
  third-party `rx-proc-ghidra` extension (stock Ghidra has no RX processor) —
  see `notes/FIRMWARE-ARCH.md` §1–2 for the evidence chain and exact commands.
- These addresses are the numbers the updater passes to the write sequence, so
  they are what the *loader* considers flash — good enough to build a patcher.
  For MAIN the window is the 24-bit mirror of the RX610's real flash mapping at
  `0xFFF00000`.
- The MAIN image's first `0x100` bytes are not a boot pattern: read as
  big-endian words they are the value `0xFFF64467` repeated. That value is the
  default handler-slug pointer used for unused slots in the MAIN image's
  handler table, so the first `0x100` bytes are simply 64 default entries; the
  table continues at `0xFFF00100` with real handler pointers. Executable code
  lives elsewhere (e.g. `0xFFF0BF07`, the OS entry `0xFFF024D3`, RESET at
  `0xFFFFC633`).
- The CONTROLLER vector table gives a free sanity check for any future
  extraction: `SP = 0x20014000`, `reset = 0x08001009`.
- `IC303` (`R4F20102NFA`, the SUB CPU) is **not populated** on this unit, yet
  the MAIN CPU has balls for the same `SCTXS`/`SCTRG`/`SCSCK`/`SCTXD`/`SCRXD`
  nets and drives them directly. Treat "SUB CPU" as optional wiring, not as a
  live peer.

## TODO

- Identify the DSP part from the main-unit schematic (sheet 3/10, 8/10).
- Resolve the service-manual numeric "Ball No." entries (`56 MICMUTE`, `22
  VTX_C`, `23 UTX_C`, `59 L_AFMUTE`, …) against the schematic, since they are
  not valid 176-LFBGA grid positions.
- Identify how boot mode is entered on the CONTROLLER (BOOT0 strap? Icom's
  serial handshake?).
