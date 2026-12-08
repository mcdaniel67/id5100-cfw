# Hardware — what the firmware and the service manual identify

Reference evidence; current installation and limits: [STATUS](STATUS.md).

The CPU identities below are now reconciled with the ID-5100 service manual
(owner's text copy `sm.txt`, parts list and port allocation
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

## Receiver taps (service manual + live read)

- RSSI is an analog input per band, converted by stock: band A `L_RSSI`
  ball D7 = AN13 = `AD3.ADDRB` `0x880A2`; band B `R_RSSI` ball B4 = AN2 =
  `AD0.ADDRC` `0x88044`. Live on 1.59 (2026-12-08): band A 124–137 raw into a
  dummy load, updating; band B ~0 while idle. Raw 10-bit, uncalibrated.
  `tools/coverage_log.py` logs it with the GPS fix to CSV/KML (read-only).
- AN14 (`TEMP`) read 607; AN10 is `IDET` (TX current).
- 2nd IF is 450 kHz on both bands, through external ceramic filters FI103
  (FM) / FI102 (FM-N, DV) around the IF IC (band A IC121); AM uses the IF
  IC's detector, selected by IC119 via `L_AMC`/`R_AMC`. An SSB receiver would
  need a hardware tap at the filter output; TX is FM-only by design.

## TODO

- Identify the DSP part from the main-unit schematic (sheet 3/10, 8/10).
- Resolve the service-manual numeric "Ball No." entries (`56 MICMUTE`, `22
  VTX_C`, `23 UTX_C`, `59 L_AFMUTE`, …) against the schematic, since they are
  not valid 176-LFBGA grid positions.
- Identify how boot mode is entered on the CONTROLLER (BOOT0 strap? Icom's
  serial handshake?).

## MAIN debug pads (CP317–CP327)

A second way into MAIN that doesn't go through the SCI5 data jack. Static
evidence only, from the service manual and the stock image: **nothing here has
been probed on the radio yet.** The bench checks are listed at the end.

### The pads

Service manual p.54 (MAIN UNIT 7/10) breaks out the RX610's on-chip-debug pins
to a row of 11 check points. p.43 (MAIN UNIT B-8059B, TOP VIEW) puts that row
on the **top edge of the top side**, beside connector `J400`.

| pad | net | RX610 ball / port | other functions |
|---|---|---|---|
| CP317 | GND | — | |
| CP318 | EMLE | E3 | low = normal; high = pins below become JTAG |
| CP319 | MD1 | F1 | mode |
| CP320 | MD0 | F2 | mode |
| CP321 | RESET (`MAN_RES`, via D300 `L1SS400`) | G1 `RES#` | |
| CP322 | TDI | A1 **P04** | **TxD4**, IRQ12-A, TMCI3 |
| CP323 | TMS | C3 **P03** | **SCK4**, IRQ11-A, TMRI3 |
| CP324 | TDO | E2 `WDTOVF#` | |
| CP325 | TRST# | C1 P02 | SCK6 (the Bluetooth SCI's clock pin, unused async) |
| CP326 | TCK | B2 **P05** | **RxD4**, IRQ13-A, TMO3 |
| CP327 | to the R902/R909 common rail (likely VCC) | — | **measure before use** |

R902 and R909 are 10 kΩ networks on TDI/TMS/TDO/TRST/TCK/EMLE/MD0/MD1. The
p.54 crop doesn't settle which of them pull up and which pull down, so meter
each pad at idle. The ball/port data is from `work/docs/rx610-pins.tsv`, and
the pad↔net order is read off the drawing, not the extracted text (which
scrambles it).

### Option 1: SCI4 on the same pads (EMLE low, the normal state)

With EMLE low, P03/P04/P05 are ordinary port pins, and **SCI4 is the one UART
stock never touches**: no SCI4 register references in `M_app` (FIRMWARE-ARCH
§4). Stock writes `P0.DDR` only as whole bytes `#0`/`#1` (`fff02877`,
`fff43c85`, `fff43e50`), so P03–P05 stay inputs and are never driven. An ESP32
on CP322 (TxD4, radio → ESP), CP326 (RxD4, ESP → radio) and CP317 (GND) gets a
hardware UART that shares nothing with the jack, the head link or the
Bluetooth SCI. Use 3.3 V logic, with ~1 kΩ in series on each line so an
unpowered ESP32 can't clamp or back-power the pins.

**Servicing it without a flash.** SCI4's vectors are in the flash vector table
and point at the default stub, so there's no ISR. Polling from the module tick
(~1130 passes/s, jittered by `aprsrx`) overruns a 1-byte RDR at 9600 baud
whenever a pass runs long. What's free is the **DTC**:

- RXI4 (vector 231) and TXI4 (232) can activate the DTC/DMAC (RX610 manual Table
  10.4: `RXI4 231 039Ch ... √ √ √`). Destination select is `ISELR231/232`,
  enable `IER1C.IEN7` / `IER1D.IEN0`.
- All four DMAC channels are taken (stock 0/1, `aprsrx` 2/3).
- Stock never starts the DTC. Its only reference is `DTCST` cleared in the
  module-stop path `fff43f5c`, and no code of ours touches `DTCVBR`/`DTCST`.
  So DTCVBR (`0x87404`) can point at a table in our pool. A **repeat-mode**
  transfer RDR4 → a 256-byte RAM ring makes a receive FIFO with zero CPU cost,
  and the module tick drains it into a second `dbg_feed` state. TX can be
  polled (we set the pace) or use a DTC normal-mode block on TXI4.
- Module stop: SCI4 is `MSTPCRB.MSTPB27`. `fff43f5c` writes **whole**
  constants to MSTPCRA/B (`0x7fffefff` / `0x7d7fffff`). That looks like the
  power-down path, but confirm live that bit 27 stays clear while the radio
  runs.

This is a RAM module first (no flash), loaded over SCI5 each boot. Once it's
proven, flash it into the platform tick.

### Option 2: JTAG on-chip debug (EMLE high)

Pull CP318 high (the probe does this) and P02–P05 + WDTOVF# become the JTAG
port. Option 1 and option 2 are **mutually exclusive on the same pads**, so
fit a header and choose per session. The payoff: halt, breakpoints and memory
access with no firmware cooperation, so no protocol to wedge.

**ID code (read this before connecting a probe).** Flash `0xFFFFFFA0–AF` in the
stock image reads:

```
45 B5 79 93 DD B4 33 57 FF FF FF FF FF FF FF FF
```

- **On-chip debugger** (Table 26.18): a control code other than FFh/52h means
  protection is on, and a wrong ID just keeps waiting. **Nothing gets erased.**
  The probe software needs that 16-byte code, which is the line above. This
  range is inside the boot block we never patch, so every NI7O build carries
  the same bytes.
- **Boot mode** (MD pins at reset, Table 26.11): control code `45h` =
  authentication method 1, and **a third wrong ID ERASES ALL FLASH**. Never
  strap MD0/MD1 into boot mode and let a tool guess. Keep the probe software's
  settings to "connect/debug, don't download, don't erase", and enter the ID
  above.
- Whether a given probe supports the RX610 is the probe's question. Check its
  target list before wiring anything. The JTAG pinout comes from the probe
  manual; map it by net name to the table above.

### RESET pad: remote recovery

CP321 is `RES#` behind diode D300. An open-drain GPIO pulling it low resets
**MAIN only**. That could recover a wedged SCI5 without the owner's hands.
Unknown: how the CONTROLLER/head reacts to MAIN resetting under it, and
whether a MAIN-only reset behaves like a power cycle for our pool (it should:
`plat_entry` clears the header on every reset). Bench-test it on a dummy load
before relying on it. It does not replace QUICK+power for the updater.

### Bench checks (in order, nothing transmits)

1. Radio off: meter CP317 = GND, then each pad's resistance to GND and to
   CP327. Radio on: CP327 voltage (expect 3.3 V); CP318 low; CP322/CP326 idle
   levels.
2. Live: `dbg.py peek 0x80014 4` (MSTPCRB), `peek 0x8C000 1` (P0.DDR),
   `peek 0x87404 4` (DTCVBR = 0?), `peek 0x8740C 1` (DTCST = 0?).
3. RAM module: clear MSTPB27, set SCI4 to 9600 8N1, poll-echo a byte with the
   ESP32. Then DTC repeat-mode RX, then the `dbg_feed` bridge.
