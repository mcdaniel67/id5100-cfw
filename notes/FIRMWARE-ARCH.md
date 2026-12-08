# MAIN firmware architecture — RX610 `ICOM3484M` (`M_app.bin`)

Reference evidence; current installation and limits: [STATUS](STATUS.md).

This note is the MAIN-side counterpart to `notes/HEAD-UI.md`. It records
how `work/images/M_app.bin` is imported reproducibly, what the image says about
the CPU and its peripherals, and which existing functions the native-APRS work
has to hook: GPS, PTT, transmit tone/audio, timers/tasks, settings and menus.

Everything below is derived from the decrypted image, the Ghidra listing, the
ID-5100 service manual (`~/Projects/Radio/id5100-ut133-hack/docs/sm.txt`) and
the public RX610 hardware manual (R01UH0032EJ0120). Where a claim is inference,
it says so; section *Unknowns* lists what is still open and the exact xref to
chase next.

## 1. Reproducible import

The CPU is a Renesas **RX610**, part **`R5F56106WNBG`** (service manual parts
list line 1901, `S.IC ... R5F56106WNBG(DX-3484A-2)`, MAIN UNIT IC300). Renesas'
ordering table for that part: 1 Mbyte program flash, 128 Kbyte RAM, 32 Kbyte
data flash, 100 MHz, package `PLBG0176GA-A` (176-pin LFBGA) — which matches the
1 MB updater window and the 1 MB image exactly.

*Stock Ghidra 12.2 has no Renesas RX processor.* Import therefore needs the
third-party `rx-proc-ghidra` extension; and the image is **big-endian data**
(`MDE = 1`), which is a *different* language id from little-endian RX.

| item | value |
|---|---|
| image | `work/images/M_app.bin` |
| SHA-256 | `c69ea05a03ff9fad80c96e3259d877d8f4127afbaf9e8d85071124e53f1b4c9e` |
| load base | `0xFFF00000` (1 MB window, `0xFFF00000`–`0xFFFFFFFF`) |
| updater window | `0x00f00000`–`0x00ffffff` (same 1 MB, 24-bit mirrored) |
| Ghidra language | `RX:BE:32:RXv2` (RXv1/RXv2 ISA, big-endian **data**, word-swapped instruction fetch) |
| compiler spec | `default` (`rx62t.cspec`) |
| RESET entry | `0xFFFFC633` (from the fixed vector at `0xFFFFFFFC`) |
| initial ISP | `0x00020000` (128 KB on-chip RAM) |
| INTB | `0xFFFFFB80` (relocatable vector table, set by reset code) |
| loader | `work/images/M_loader.bin`, SHA-256 `483b17f2ff0c84068d4466c79e91f736405d88559a57515c2bc1c3a0151fa90e`, base `0x00000290`, entry `0x290`, same language |

Setup and run (this is exactly what was executed):

```sh
# one-off: extension for this Ghidra install (12.2 DEV, /opt/ghidra)
curl -LO https://github.com/redballoonsecurity/rx-proc-ghidra/releases/download/v0.2.1/ghidra_12.2_PUBLIC_20261202_rx-proc-ghidra.zip
sha256sum ghidra_12.2_PUBLIC_20261202_rx-proc-ghidra.zip   # 6527cb063fe5ea509f5078e53d3a6e2454d6e327852c5c777dfc7d5d02c3a3df
unzip -q ghidra_12.2_PUBLIC_20261202_rx-proc-ghidra.zip -d ~/.config/ghidra/ghidra_12.2_DEV/Extensions/

# every time: verify hashes, import, analyse, export
GHIDRA_INSTALL_DIR=/opt/ghidra mise x python@3.12 -- \
    tools/rx/rx_analyze.py --project work/rx/project --out work/rx
```

`tools/rx/rx_analyze.py` pins both image hashes, loads each raw image, applies
the image base with `Program.setImageBase()` **before** analysis, seeds
`M_loader`'s entry point by hand, runs the standard analysis, and writes:

| output | content |
|---|---|
| `work/rx/M_app.lst` | every instruction: address, stored bytes, mnemonic |
| `work/rx/M_app.functions.tsv` | 5 472 functions (entry, size, name) |
| `work/rx/M_app.strings.tsv` | printable runs ≥4 bytes with instruction xrefs |
| `work/rx/M_app.refs.tsv` | every distinct absolute reference target + hit count |
| `work/rx/M_app.decomp/` | one C file per function, `INDEX.txt` in address order |
| `work/rx/project/` | the persistent Ghidra project (git-ignored, re-runs reuse it) |

`tools/rx/rx_xref.py` answers call-graph questions offline from those exports
(`callers`, `callees`, `find <symbol>`, `show <addr>`, `asm <addr> [n]`) — it needs
no Ghidra session, so tracing a keying chain is a one-line query.

`tools/rx/rx_regmap.py` annotates the peripheral references against a local
`pdftotext -layout` copy of the RX610 manual:

```sh
pdftotext -layout R01UH0032EJ0120.pdf work/docs/rx610.txt     # vendor PDF, not committed
tools/rx/rx_regmap.py work/docs/rx610.txt work/rx/M_app.refs.tsv \
    --tsv work/rx/M_app.peripherals.tsv
```

Two pitfalls worth keeping in mind:

1. **`baseAddr` is silently ignored** by Ghidra's `BinaryLoader` through the
   pyghidra API (the block stays at 0). Loading at 0 and analysing gives 1 594
   functions instead of 5 472 and garbage at every known code address, because
   the extension's vector-table analyzer never finds the fixed vector table.
2. `pyghidra.start()` picks up extensions from
   `~/.config/ghidra/ghidra_12.2_DEV/Extensions/` (the settings dir named by
   the install's version/release), not from `/opt/ghidra`.

## 2. Why `RX:BE` — the evidence chain

* Data reads as big-endian: the 32-bit values at `0xFFFFFBD0`… are
  `0xFFFFDF27`, `0xFFFFDF3D`, `0xFFFFDF53`… — 22 bytes apart, i.e. pointers to
  22-byte vector stubs that sit inside the 1 MB image. Read little-endian the
  same bytes give `0x27DFFFFF`, outside the flash window.
* The OS banner itself says so: `*-----*Smalight OS for RX600(BIG) Ver3.10
  *-----*`.
* Instruction decode agrees only in BE mode: at `0xFFF641F8` the BE language
  yields `MOV.L #0x87000,R5; BCLR #0x0,0x40[R5].B; … BSR.W`, while the LE
  language decodes the same bytes as invalid/impossible code. Analysis in BE
  mode produces 5 472 functions and 186 314 instructions; LE mode produces 1.
* The reset vector at `0xFFFFFFFC` (`0xFFFFC633`) disassembles to a textbook
  RX reset prologue (`CLRPSW I`, wait for ICLR, `MVTC ISP`, `MVTC INTB`, clock
  and module-stop setup) — see `FUN_ffffc633`.

RXv2 covers the RX610 (RXv1 core) instruction set; `RX:BE:32:RXv3` decodes the
same code identically here (v3 is a superset), so v2 is used to keep the
listing honest about what the part can execute.

## 3. Boot and OS skeleton

| address | what it is |
|---|---|
| `0xFFFFC633` | RESET. Waits for `PSW.I`, `ISP = 0x20000`, `INTB = 0xFFFFFB80`, `SCKCR = 0x01820100`, `MSTPCRA/B = 0xFFFFFFFF`, `MSTPCRC = 0xFFFF0000`, then compares `"Icom Inc"` at `0xFFFFBFF0` with the boot block's copy: match → app entry below; mismatch → `0xFFFFE019`, `0xFFFFC1BB` (SCI1 init), `0xFFFFC6D3` = resident **boot server**, never returns (`BOOT-BLOCK.md`) |
| `0xFFF00000` | 4-byte handler-pointer table; unused slots hold `0xFFF64467`, which is why the first `0x100` bytes look like a repeating `ff f6 44 67` fill |
| `0xFFF001E8` | slot pointing at `0xFFF2451B`, the DAC/DMA tone sample ISR (§5.1) |
| `0xFFFFBFE8` | boot descriptor pointer → `0xFFF00400`; the reset code jumps to `[0xFFF00400 + 0x7C]` = **`0xFFF024D3`**, the OS/app entry |
| `0xFFFFFB80` | relocatable interrupt vector table (set into `INTB` by reset) |
| `0xFFFFFF80` | fixed vector table (reset + reserved vectors) |

The `0xFFF00400` descriptor is a table of 32-bit entries whose unused slots are
the `0xFFF64467` default stub, with real entry points in the occupied slots
(`+0x7C` = `0xFFF024D3`). Treat it as the OS boot/API table; its full layout is
not mapped yet.

### 3.1 `M_loader.bin`

The 860-byte loader imports at `0x00000290` (the updater's own window
`0x00000290–0x000005eb`), entry `0x290`, same language; analysis yields 316
instructions in 11 functions. It decodes cleanly as RX BE code and opens with
`ADD #-0x10c,SP,SP`, then pokes the watchdog window register (`0x88028` =
WDT `TCSR`/`WINA`, written with `0x5a01`/`0x5afe`/`0x5a5f` selector words) and
reads a port input (`0x8C041` = P1 `PORT`) in its wait loops. Treat it as the
"keep the RX alive while the host streams" stub; its flash-programming half is
not mapped yet (out of scope for this pass).

## 4. Peripheral map — what the firmware actually touches

`work/rx/M_app.refs.tsv` lists 317 distinct peripheral-window targets, resolved
against the RX610 manual by `tools/rx/rx_regmap.py`
(`work/rx/M_app.peripherals.tsv`). Grouped by module:

| module | refs | registers touched | reading |
|---|---|---|---|
| ICU | 307 | `IR0xx` (0x87040+), `ISELR`, `IER0x` (0x8720x), `IPR` (0x873xx), `IRQER/IRQCR` (0x8C301+) | heavy interrupt configuration; interrupt-driven firmware |
| SCI0 | 136 | 0x88240 block | SD card (clock-synchronous: `TxD0`/`RxD0`/`SCK0`) |
| SCI5 | 73 | 0x8268 block | RS-232C (`TxD5`/`RxD5` = `TX232`/`RX232`) |
| SCI1 | 59 | 0x88248 block | **control-unit link** (`TxD1`/`RxD1` = `TX_DATA`/`RX_DATA`) |
| SCI2 | 53 | 0x88250 block | remaining UART — CI-V/CLONE candidate |
| SCI3 | 39 | 0x88258 block | DSP serial (`TxD3`/`RxD3` = `DSP_SO`/`DSP_SI`) |
| SCI6 | 17 | 0x8270 block | Bluetooth (`TxD6`/`RxD6` = `BTTXD`/`BTRXD`) |
| DMAC0/DMAC1 | 79 | 0x82000/0x82200 blocks | DMA: DAC tone playback (§5.1) and serial |
| TPU0–TPU11 | 41+… | 0x8110 + 0x10×n (TPU6 0x8180, TPU7 0x8190, TPU8 0x81A0) | timers; TPU8 = DAC sample clock (§6.2a), TPU3 = slower companion timer |
| ports P0–PF | ~350 | 0x8C000+n `DDR`, 0x8C020+n `DR`, 0x8C040+n `PORT`, 0x8C060+n `ICR`, 0x8C080+n `ODR`, 0x8C0C0+n `PCR` | GPIO for every radio net below |
| AD0–AD3 | 34 | — | analog inputs (RSSI, TEMP, IDET, VOX, LV) |
| BSC | 42 | 0x81300+ | external bus → IC304 `RMLV0416EGBG` 256K×16 SRAM |
| WDT, FLASH, CRC, DTC | 28 | 0x88028 (`TCSR`/`WINA`), FACI | watchdog, CRC engine, data transfer controller |

Notable *absence*: no I²C (RIIC) references at all, so the EEPROM
(`M24M02`, `ESIO`/`ECK`) and the RTC (`S-35390A`, `RTC_SDA`/`RTC_SCL`) must be
bit-banged on port pins. No SCI4 references.

## 5. Net → CPU pin map (MAIN, ball-layout level)

Service manual port-allocation tables ("Ball No." = BGA grid on page 4-7/4-8)
joined with RX610 manual Table 1.3 (BGA ball → port → alternate function). This
is what makes the firmware's GPIO writes nameable:

| net | ball | port | MCU function | note |
|---|---|---|---|---|
| `DTMF` (tone out) | B1 | **P67** | **DA1** (10-bit D/A ch.1) | DTMF / beep / ETONE analog output → §5.1 |
| `DTCS` | C2 | **P66** | **DA0** (D/A ch.0) | second tone channel (sub-audible tones) |
| `DA_STB`/`DA_CK`/`DA_DATA` | A12/D11/D1 | **P63/P64/P65** | GPIO, `DR(P6)` `0x8C026` bits 3/4/5 | bit-banged serial link to the external audio D/A (`0xFFF6769C` clocks a value out, `0xFFF67754` strobes `DA_STB`) |
| `DTMUTE` | C9 | **PG3** | GPIO out, `DR(PG)` `0x8C030` bit 3 | tone-signal modulation mute, L = mute; driven by `0xFFF1B1F6` |
| `MICMUTE` | 56 | — | GPIO out | mic mute switch, H = mute |
| `VTX_C` / `UTX_C` | 22 / 23 | — | GPIO out | TX power control per band, H = transmitting |
| `TX_DATA`/`RX_DATA` | M2/N1 | **P26/P25** | **TxD1/RxD1 (SCI1)** | control-unit link |
| `TX232`/`RX232` | M12/P13 | PC7/PC6 | **TxD5/RxD5 (SCI5)** | RS-232C |
| `SD_TXD`/`SD_RXD`/`SD_SCK` | N3/R1/P2 | P20/P21/P22 | **TxD0/RxD0/SCK0 (SCI0)** | SD card |
| `DSP_SI`/`DSP_SO` | N4/R2 | P16/P17 | **RxD3/TxD3 (SCI3)** | DSP serial |
| `BTTXD`/`BTRXD` | E4/D2 | **P00/P01** | **TxD6/RxD6 (SCI6)** | Bluetooth module |
| `SCSCK`/`SCRXD`/`SCTXD` | H14/H15/N13 | PH0/PH1/PH2 | GPIO | sub-CPU (IC303) clock/data |
| `SCTRG`/`SCTXS` | R11/R12 | (P97?/PH3) | GPIO | "TRG"/"TXS" handshake to the sub CPU. Not the keying path traced in §6.3 (IC303 is unpopulated); the band TX enable goes out through the IC316 expander |
| `BT_SW` | J15 | P70 | GPIO out | Bluetooth unit power |
| `IOSTB`/`IOEN` | K3/K15 | P32/P74 | GPIO | expander strobe/enable |
| `ECK`/`ESIO` | M7/N7 | P57/P56 | GPIO | EEPROM bit-banged I²C |
| `RTC_SCL`/`RTC_SDA`/`RTC_IRQ` | R6/N6/J4 | P35/P36/P34 | GPIO(+IRQ) | RTC bit-banged I²C + alarm IRQ |

Balls shown without a port are the numeric entries in the service manual that
do not correspond to a valid 176-LFBGA grid position (e.g. `56`, `22`, `23`);
they are recorded as **unresolved** rather than guessed. `MIC_PTT` (G4 = P86)
and `H_PTT` (P6 = P84) *are* resolvable and are inputs.

## 6. Native APRS dependencies

### 6.1 Transmit tone path — the DAC/DDS generator (fully traced)

This is the existing "tone generation" the APRS modem can reuse: the radio
already synthesises arbitrary tones with the RX610's 10-bit DAC, fed by DMA
from a RAM buffer that a timer ISR refills from a generated wavetable.

```
TPU3 (0x88140, TGRA=189, PCLK/64) → TGI3A / IR122 refill interrupt
        │  handler slot 0xFFF001E8 → FUN_fff2451B
        ▼
ISR FUN_fff2451B @ 0xFFF2451B   fills 8 samples into one buffer half
    phase acc 0 (16-bit @ 0xC19C) += inc0 (0xC1A0)
    phase acc 1 (16-bit @ 0xC19E) += inc1 (0xC1A2)
    sample = sine64[(acc0 >> 8) & 0x3f] + sine64[(acc1 >> 8) & 0x3f]
    store into 16-entry half-buffer @ 0xC2A4 / 0xC2B4     (double buffered)
        ▼
TPU8 (0x881A0, TCR=0x29, TGRA=379) → TGI8A DMA trigger, PCLK/4
        ▼
DMAC0 (0x82000/4/8) and DMAC1 (0x82200/4/8):
    DMCSA = 0x0000C2A4, DMCDA = 0x000880C2 (DADR1), DMCBC = 0x20 / 0x40
        ▼
D/A converter ch.1: DADR1 0x880C2, DACR 0x880C4 bit7 (DAE) enabled
        ▼
analog `DTMF` net (ball B1 = P67/DA1) → DTMUTE gate (PG3, L = mute) → modulator
```

Code and tables:

| address | role |
|---|---|
| `0xFFF243BB` | start tone by index: looks up two increments, seeds the phase accumulators, fills one buffer, sets `TPU8.TGRA`, starts DMA and TPU3, enables the DAC |
| `0xFFF2450D` | wrapper: takes the tone index from RAM `0x10319` and calls the above |
| `0xFFF24336` | builds the 64-entry wavetables: `sine[i] = (rom64[i] * scale) >> 9 + 0x100` for both `0xC1A4` and `0xC224`; `scale` is a byte read from RAM `0x390 + …` |
| `0xFFF2451B` | refill ISR (IR122 = TPU3 `TGI3A`), fills 8 samples per call and toggles half-buffers |
| `0xFFF242CD` | start DMA0/DMA1 → `DADR1`, then `DACR |= 0x80` |
| `0xFFF24628`, `0xFFF246B5` | stop: disable DMA interrupt, mask timer, DAC off path |
| `0xFFF2471E` | both DAC data registers = 0, `DACR = (DACR & 0xDF) \| 0xC0` (output enable) |
| `0xFFF24736` | DAC fade-out ramp on both channels |
| `0xFFF031C5` | *sample playback* variant: takes a length from `0xFFFBAD38[sound_id]`, then `0xFFF242CD` |
| `0xFFFAE51C`, `0xFFFAE524` | 16-bit phase-increment tables (DTMF low group / high group) |
| `0xFFFAE52C` | 64-entry 16-bit sine table (`0, 0x30, 0x60, 0x94, …`, negative half later) |
| `0xFFFBDC98`, `0xFFFBDCA8` | 16-byte index tables: tone number → row increment / column increment |
| `0x390` (RAM) | per-tone amplitude/scale bytes for the wavetable builder |

The exact sample rate is derived in §6.2a: TPU8 generates one 16-bit DMA sample
at `fs = PCLK / 4 / 380 = 32 336.84 Hz`, while TPU3 refills eight samples at
`PCLK / 64 / 190 = 4 042.11 Hz`; the ratio is exactly eight. The stock ISR
indexes the 64-entry table with `(phase >> 8) & 0x3f`, so its effective phase
modulus is 16384, not 65536. The increment tables `353, 390, 432, 477` / `613,
677, 748, 827` are therefore `round(f · 16384 / fs)` for the eight DTMF
frequencies (697/770/852/941 and 1209/1336/1477/1633 Hz). All eight round
correctly, independently confirming the timer and accumulator model.

### 6.2 GPS — what MAIN does, and what it does not

Hardware ownership is settled and matches `HEAD-UI.md`: the GPS module
(EP13, `GPS-123B-077`) hangs off **CONTROLLER IC2** (`G_TXD`/`G_RXD`, pins
25/26; `G_RES`/`GPSC`, 30/31). MAIN has no GPS UART net in its port table.

MAIN nevertheless contains a complete NMEA text pipeline, fed with text that
arrives over the control-unit link. The controller side is mapped in
`HEAD-UI.md`: USART2 receives the GPS stream, the controller normalises
enough to decide a sentence is complete, and forwards the **raw NMEA bytes in a
USART3 field** (`+0x1c`…`+0x43`, 0x28 bytes). MAIN therefore re-parses the
sentence text — which is exactly what the chain below does (a 0x28-byte field
reassembled into MAIN's 0x54-byte line buffer). The chain, all verified:

| address | role |
|---|---|
| `0xFFF8FBAD` | link receive: reads SCI1 `SSR`(0x8824C)/`RDR`(0x8824D), tracks `0xFE`/`0xFD` frame delimiters, buffer index `0x17CBB` |
| `0xFFF6E7B1` | moves text from the receive ring (`0x12050`) into a 0x54-byte GPS buffer at `0x14D35` |
| `0xFFF6E86F` | GPS task state machine (states in `0x14D8A`), calls `0xFFF6E8C2` (seek `$`) and `0xFFF6E8F4` (collect ≥10 bytes), then feeds |
| `0xFFF38437` → `0xFFF38407` | appends to a 200-byte NMEA ring buffer at `0x112AE` (head/tail `0x11376`/`0x11377`) |
| `0xFFF6CD3B` | line assembler: from `0x112AE`, `$` resets, `\r`/`\n` terminates into buffer **`0x14CAA`**, then calls the classifier and three handlers |
| `0xFFF6E639` | sentence classifier: compares `$GPZDA/$GPGGA/$GPGLL/$GPGSA/$GPGSV/$GPRMC/$GPVTG` → bitmask in `0xD3DA`; returns 0 if the sentence type is not enabled |
| `0xFFF6E527`, `0xFFF7287B`, `0xFFF6D807` | per-sentence handlers (field parsing / state update) — entry points only, not yet attributed |
| `0xFFF6C4D0` | GPS status string helper: copies one 0x14-byte record (`No Position` / `No Posi & GPS Start` / `Old Position` / `Old Posi & GPS Start`, four-entry table at `0xFFFC9EAD`) into RAM `0x142CD` and sets flag bit 7 of `0x142B6` |
| `0xFFF73CF1`, `0xFFF73D31`, `0xFFF739E7` | NMEA *builders*: emit `$GPGGA,…` and `$GPRMC,…` (offsets at `0xFFFCC154`/`0xFFFCC171`) — used for reporting, not for the fix itself |
| `0xFFF6C3D2`/`0xFFF6C41F`/`0xFFF6C4D0` | callers of the status helper |
| strings | `GLL,GGA,RMC,GSA,VTG,ZDA,GSV,` at `0xFFFC9EAD`, `C:\ID-5100\Gps`, `C:\ID-5100\Csv\GpsMemory` (`0xFFFCA848`+), `My Latitude`, `My Longitude`, `GPS Time Stamp` |

Consequences for the project, stated plainly:

* the *fix* itself is produced by the controller; MAIN consumes NMEA text. Any
  APRS code in MAIN should therefore read MAIN's own copy of the current fix
  rather than a GPS UART (which does not exist on this CPU);
* MAIN already parses the sentence types an APRS beacon needs (GGA/RMC/GSA),
  so the parsed lat/long/time fields are the right thing to hook;
* `C:\ID-5100\Csv\GpsMemory` shows MAIN also persists positions to SD.

**Where the current fix lives (MAIN side).** The parsers feed a small fix
block at RAM **`0x13B7E`–`0x13B96`**, and — more useful than the field layout —
there is an accessor pair the APRS code can call instead of re-parsing NMEA:

| API | what it does |
|---|---|
| `FUN_fff228b7(buf)` | latitude getter → `FUN_fff856ad(buf, 0x13B8E)`, formats a 10-byte field (degrees/minutes/hemisphere) |
| `FUN_fff228c1()` | longitude getter, returns the 32-bit value at `0x13B92` |
| `FUN_fff22769(buf)` / `FUN_fff22750(buf)` | copies the 4-byte values at `0x13B8E` / `0x13B8A` |
| `FUN_fff23D40(a,b,c)` / `FUN_fff23D6C(a,b)` / `FUN_fff23D5E(...)` | setters writing `0x13B82/83/84`, `0x13B7F/0x13B80` (guarded by `FUN_fff42674`/`FUN_fff42691`) |
| `0x13B7E`, `0x13B7F`, `0x13B82`, `0x13B83` | status/quality bytes; `0x13B7E` is compared against `3` in several consumers |

So `0x13B8E` = latitude, `0x13B92` = longitude (adjacent 32-bit words), and
`0x13B88` = a second 32-bit coordinate that many display/format paths read.
The NMEA builders in §6.2 use exactly these getters (`FUN_fff73AFF` →
`FUN_fff228B7`, `FUN_fff73B51` → `FUN_fff22782(1)`), which is the independent
confirmation that they are the radio's own position rather than a scratch copy.
The *writer* chain into this block is still unidentified (§8 item 2).

### 6.2a Exact clock and sample timing (closed)

| step | value | evidence |
|---|---|---|
| crystal | **12.288 MHz** (X300, `CR-864(SMD-49/12.288 MHz)`, tagged `MAIN CPU CLOCK`) | service manual parts list |
| `SCKCR` (`0x80020`) | `0x01820100` — written at reset (`0xFFFFC652`) and re-written by the audio init `0xFFF240AF` before tones are used | listing |
| ICLK | ICK[3:0] = b27–24 = `0001` → ×4 → **49.152 MHz** | RX610 manual §7.2.1 |
| PCLK | PCK[3:0] = b11–8 = `0001` → ×4 → **49.152 MHz** | ” |
| BCLK | BCK[3:0] = b19–16 = `0010` → ×2 → 24.576 MHz | ” |
| sample timer | **TPU8** (`0x881A0`), `TGRA` (`0x881A8`) = `0x17B` = 379 | `0xFFF2446D`/`0xFFF2447A` |
| TPU8 sample/DMA timer | `TCR = 0x29` (PCLK/4, clear on TGRA), `TGRA = 379`; TGI8A is DMAC trigger 21, one 16-bit sample per event | `0xFFF241AC`, `0xFFF2447A`, `FUN_fff240af` DMCRA/DMMOD setup |
| DAC sample rate | **fs = 49 152 000 / 4 / 380 = 32 336.84 Hz** | timer arithmetic; DTMF table independently agrees |
| refill timer | TPU3 `TCR = 0x2B` (PCLK/64, clear on TGRA), `TGRA = 189` → **4 042.11 Hz** | `0xFFF244C8`, `0xFFF244D4` |
| refill interrupt | vector 122 / offset `0x1E8` = **TPU3 TGI3A**, IR122 at `0x8707A`; slot `0xFFF001E8` points to `0xFFF2451B` | RX610 interrupt table, handler table and ISR flag clear |
| per-refill work | 8 DAC samples into alternating halves at `0xC2A4` / `0xC2B4`; TPU8 consumes one per TGI8A | `0xFFF2451B`, `0xFFF242CD` |

Correction to an earlier pass of this note: `0x88170` is **`TSTRB`** ("TPU unit 1
timer start", bits = TPU8…TPU11), *not* a timer control register — the tone
start sets `TSTRB` bit 2 (`0xFFF244C1`) and `TSTRA` bit 3 (`0xFFF244E8`, TPU3).
`0x88140` is TPU3 (`TCR = 0x2B`, `TGRA = 0xBD`): the now-proven eight-sample
refill timer. TPU7 is `0x88190`. TPU8 TGI8A's CPU handler-table slot
`0xFFF0025C` remains the default stub because TGI8A activates DMAC directly.

**Bell 202 consequence.** If the stock 14-bit phase convention were reused at
the stock sample rate, `inc = round(f · 16384 / fs)`:

| tone | inc | value |
|---|---|---|
| 1200 Hz (mark) | 16384·1200/32336.84 | **608** |
| 2200 Hz (space) | 16384·2200/32336.84 | **1115** |

No integer number of samples per 1200-baud symbol exists at the stock rate
(`fs/1200 = 26.95`). The fixed-beacon target therefore scales both timer
periods by 4.75 while preserving their 8:1 relationship: TPU8 `TGRA=79` gives
153 600 DMA samples/s and TPU3 `TGRA=39` gives 19 200 refills/s × 8 samples.
That is exactly 128 samples/symbol; the target's independent 16-bit DDS uses
increments 512 (1200 Hz) and 939 (2200.78 Hz).

### 6.3 PTT and TX keying (enter-TX / leave-TX traced)

The enter-TX / leave-TX path is now traced end to end on MAIN, with the
software writes named. Queries below are reproducible offline with `tools/rx/rx_xref.py`
(`callers`, `callees`, `find`, `show`, `asm`) over the existing exports.

**Enter-TX (PTT asserted) chain**

| # | function | what it does |
|---|---|---|
| 1 | `FUN_FFF39DFC` | reads `PORT(P8)` = `0x8C048` bit 6 = **`MIC_PTT`** (ball G4 = P86, active low) once per main-loop pass and calls `FUN_FFF44506(pressed)` |
| 2 | `FUN_FFF44506` | **TX-request arbiter**. When its gates pass it sets `0x11FF0 \|= 0x02` (request source 1) or, on the second path gated by `FUN_FFF37EAB`/`0x138A7`/`0x12426` bit 7, `0x11FF0 \|= 0x04` (source 2); otherwise it clears those bits (`&= 0xF5`/`0xEB`). It also fires the PTT beep (`FUN_FFF03264(2,1,…)`) for the other source value. These two bits are written **nowhere else** in the image. |
| 3 | `FUN_FFF44B2B` | **evaluator**: returns "transmit" iff `0x11FEE != 0`, `0x11FF0 & 0x40 == 0` (band not already active), `0x11FDD == 0`, and `0x11FF0` bit 1 (`0x02`) or bit 2 (`0x04`) is set |
| 4 | `FUN_FFF45C20` | main-loop **TX/RX arbiter task**: calls `FUN_FFF45354(band)` when (3) returns nonzero (`0xFFF45C20` line ~196) and `FUN_FFF45495(band)` on the way back out (line ~237) |
| 5 | `FUN_FFF45354` | **enter-TX**. Per-band transmit preparation (24 callees: `FFF6C86A`, `FFF6A6AD`, `FFF6C3D2`, `FFF72B8F`, `FFF270B0`, and `FFF451E1` which produces the power/TX setup written to `0x654`, `0x656`–`0x65B`), sets `0x12422 \|= 0xC0`, then calls **`FUN_FFF43026(1, band)`**, sets `0x65C \|= 0x40` and `0x65B \|= 0x10` |
| 6 | `FUN_FFF43026(1, band)` | sets `*(0x675 + band*0x20) \|= 0x80` — the per-band **TX flag**; `FUN_FFF4330A` is the per-band sequencer that steps that 0x20-byte structure |
| 7 | `FUN_FFF6568D` | maps the band TX state onto the **expander image**: `0x140A5` bit 0 = band A, bit 4 = band B (plus a per-band ramp hook `i*0x20 + 0x675`) |
| 8 | `FUN_FFF672D4` | **band-apply dispatcher**: clears `0x140C4`, calls `FFF6568D`, `FFF657B9`, `FFF6580F`, `FFF64AF3`, `FFF64CEC`, `FFF65607` in order, and is the **only caller of `FUN_FFF6819C`** |
| 9 | `FUN_FFF6819C` | shifts the 3-byte expander image `0x140A4`–`0x140A6` out (`FUN_FFF675ED` per byte), then clears `IOSTB` (`DR(P3)` = `0x8C023` bit 2); `FUN_FFF68148` sets `IOEN` (`DR(P7)` = `0x8C027` bit 4) |

**Leave-TX (PTT released)**: the arbiter task `FUN_FFF45C20` itself clears the
request — `0x11FF0 & 0x04` → `&= 0xEB` (bits 2 and 4), `0x11FF0 & 0x02` → `&= 0xF5`
(bits 1 and 3) — sets `0x11FDF |= 1` and plays the release beep (sound id 3), then
calls `FUN_FFF45495(band)`, which restores the RX-side state (`FFF45290`,
`FFF2514E`, `FFF44F22`, `FFF6C41F`) and, once the band step counter `0x11FDD`
reads 5, calls **`FUN_FFF43026(0, band)`** so the expander TX bits return to
their idle value. `FFF45B4A` and `FFF452B3` close the sequence.

So the complete enter-TX sequence is:

```
MIC_PTT (P86) ─► FFF39DFC ─► FFF44506 ─► 0x11FF0 |= 0x02
                                             │
                          FFF44B2B (evaluate)│
                                             ▼
   main loop ─► FFF45C20 ─► FFF45354 ─► FFF43026(1,band) ─► 0x675+band*0x20 |= 0x80
                                             │
                          FFF4330A (sequencer)│
                                             ▼
                         FFF6568D ─► 0x140A5 bit0/bit4 ─► FFF672D4 ─► FFF6819C
                                             │
              IOSTB (0x8C023 b2) / IOEN (0x8C027 b4) ─► IC316 expander ─► VTX_C / UTX_C
```

**False leads, killed with evidence**

* `0x5BD` / `FUN_FFF0DEDB` — a command/state sequencer (`0x5B6 = 0xE1/0xE6/0xE8`
  through `FFF0CDDB`); its "keyed" bit 2 is read only inside that function.
* `FUN_FFF0CD72` — serial-role switch (`SCI5`/`SCI2` mode), not TX power.
* "`FFF44506` only beeps" (an earlier pass of this note) — **wrong**: it is the
  TX-request arbiter *and* it fires the beep for one of its source values.
* `0x140C4` is not a key bit but the **pending-change bitmap** for band control
  (0x20 = band A, 0x10 = band B, 0x80 = force); `FFF650xx`/`FFF66EA7`/
  `FFF670CD` family are band-property setters, not keying.

**What static evidence cannot settle** — three residuals, expanded in §8.1:

* **request-source mapping** (which sources feed the arbiter `FFF44506`; the
  CI-V `1C` ingress is still unidentified),
* **expander bit polarity** (`0x140A5` bit 0/4 go low on key, the manual says
  `VTX_C`/`UTX_C` are high-while-transmitting),
* **bit→net identity** (bits 0/4 → `VTX_C`/`UTX_C` is inference from the
  per-band split, not a traced wire).

### 6.4 Timers and tasks

* No CMT references at all: periodic work uses **TPU** channels.
* **WDT is a reset tool, not a hang guard (static).** The app writes the WDT
  (`TCSR` `0x88028`, `RSTCSR` `0x8802A`) only at the startup gate
  (`FFF62F40`, clear `RSTCSR`) and in the deliberate reset routine
  `FFF6438C` (interrupts off, `TCSR = FF` watchdog mode, `TCNT = FE`,
  `RSTE`, then spin until reset). No periodic kick exists, so the timer is
  expected off at runtime and a hung main loop would not reset MAIN.
  Confirmed live on 1.58 (TCSR `18`, TCNT static; a 3.22 s keyed hang held
  TX with no reset). The 1.59 dead-man reuses the reset sequence from the
  CMT0 IRQ.
* `TPU8` (`0x881A0`, `TGRA 0x881A8 = 379`) = DAC sample clock (§6.2a).
* `TPU3` (`0x88140` block, `TGRA 0x88148 = 0xBD`) is the eight-sample refill
  timer; its TGI3A handler is `0xFFF2451B` through slot `0xFFF001E8`.
  `0x88170` is `TSTRB` (TPU unit 1 start, bits = TPU8…TPU11) and is
  set/cleared around tone start/stop — not a control register (§6.2a).
* `DMAC0`/`DMAC1` are the audio engines; `DMAC1` mirrors `DMAC0` for the same
  destination, so one channel likely services the DAC and the other the serial
  side.
* `INTB = 0xFFFFFB80`; the fixed table is at `0xFFFFFF80`; handler slots in
  `0xFFF00000…` use `0xFFF64467` as the default stub.
* The OS layer is an "Smalight OS" build (`Ver3.10`) with a boot descriptor at
  `0xFFF00400` and entry `0xFFF024D3`.
* **Scheduler context (now mapped):** there is no preemptive task table. The
  main loop around `0xFFF63DF3`…`0xFFF63F27` is a flat, fixed sequence of
  non-blocking task calls — `FUN_FFF63B9C` is one of the big batches
  (`FUN_FFF0DEDB`, `FUN_FFF6E7AB` GPS text mover, `FUN_FFF25B74` sound,
  `FUN_FFF0316C`, …), and the loop re-runs them forever. Timing-sensitive work
  happens in the ISRs (TPU8 → DAC, SCI RX/TX), not in the loop.
* Therefore a beacon task is **one more call in that loop**, using the same
  cooperative pattern: a state machine that advances on a tick counter, with the
  AFSK samples produced in the TPU8 ISR. No new interrupt, no new stack.
* **Safest callable abstraction for a future beacon (no raw register writes):**
  assert/release PTT by raising the *stock* TX request — call the arbiter
  `FUN_FFF44506(1)` / `FUN_FFF44506(0)` and let `FFF44B2B` → `FFF45C20` →
  `FFF45354`/`FFF45495` do the sequencing, mutes, power setup and expander
  update — and emit the waveform through the tone API (`FUN_FFF2450D` for a tone
  index, `FUN_FFF03264(id,1,dur)` for the sound path). A beacon module must
  never write `0x140A4`–`0x140A6`, `0x140C4`, `0x11FF0` or the DMAC/DAC
  registers itself: those are the stock state machines' private state, and
  writing them desynchronises the band sequencer (`0x11FDD`) and the expander
  shadow (which is only pushed when the shadow differs, `FFF6819C`). Gate the
  beacon on the same `0x11FEE`/`0x11FDD` state so an operator PTT or an existing
  transmit always wins.
* **Safe manual trigger for a fixed beacon:** the existing sound entry
  `FUN_FFF03264(id, on, duration)` is what the PTT beep already uses
  (`FUN_FFF44506`) and what the CI-V/UI paths call; it lands in the same
  DAC/DMA chain (`FUN_FFF031C5` → `FUN_FFF242CD`). A first “fixed beacon”
  integration can therefore emit a precomputed AFSK buffer through that path
  with no RF keying at all (tones only, `DTMUTE` still gating), which is the
  safe bench-free test before the traced key path (§6.3) is used.

### 6.5 Settings and storage

| storage | hardware | firmware side |
|---|---|---|
| settings EEPROM | `M24M02` (2 Mbit, I²C) at `ESIO`/`ECK` = P56/P57 | bit-banged (no RIIC refs); driver not yet identified |
| RTC | `S-35390A` at `RTC_SCL`/`RTC_SDA` = P35/P36, alarm `RTC_IRQ` = P34 | bit-banged; IRQ configured in ICU |
| external SRAM | `RMLV0416EGBG` 256K×16 (IC304) | BSC configured (42 refs) |
| SD card | SCI0 clock-synchronous (`SD_SENC`, `SD_SW`, `SD_PTC`, `SD_CS`) | 136 refs, FAT/CSV layer (`C:\ID-5100\Csv\*`, `GpsMemory`, `VoiceRec`, `RxLog`, `QsoLog`) |

The EEPROM driver is the next thing to find for settings work: search for the
hot bit-banging loop on P56/P57 (`0x8C038`/`0x8C039` DR, `0x8C058`/`0x8C059`
PORT, `0x8C0C0`-area PCR for pull-ups).

### 6.6 Menu / display content

The menu *screen tree* belongs to the controller (`HEAD-UI.md`), but the
**display-item vocabulary is MAIN's**, and it is a compact, indexable table — the
best hook for adding an "APRS" item later:

* table at **`0xFFFAD6A8`**, 8-byte entries `{char *label; u8 len; u8 code; u16 0}`
  terminated by `code == 0xFF` (that sentinel entry is the literal string
  `NOT_FOUND`);
* `FUN_fff8A659` is the lookup: walk the table until `entry.code == requested
  code`, copy `entry.len` bytes from `entry.label` into the caller's buffer;
  `FUN_fff8AFA8` is a thin wrapper;
* codes seen: `0x01 ON`, `0x00 OFF`, `0x22 GPS Time Stamp`, `0x23 GPS Message`,
  `0x04 My Latitude`, `0x05 My Longitude`, `0x06 My Altitude`, `0x02 Frequency`,
  `0x03 Mode`, `0x07 RF Power`, `0x08 S Meter`, `0x09/0x0A/0x0B RPT/TX/RX Call
  Sign`, `0x0C/0x0D/0x0E RX Latitude/Longitude/Altitude`, `0x10..0x18` D-PRS
  fields (Course, Speed, Power, Height, Gain, Directivity, Object/Item Name,
  Data Type, Temperature), `0x19` Rainfall, `0x1A/0x1B` Rainfall windows,
  `0x1C` Wind Direction, `0x1D/0x1E` Wind/Gust Speed, `0x1F` Barometric,
  `0x20` Humidity.

That is the D-STAR/D-PRS custom-display item set: MAIN formats a value for a
code and the controller shows it. A new APRS item is therefore a table entry
plus a formatter, not a new protocol — but the *code → value* formatter and the
code→screen registration in the link handler are still unmapped (§8 item 3).

## 7. Architectural implications

* The transmit-tone injection point is known and is *not* a hack: the radio
  already streams a RAM buffer into the DAC via TPU8-triggered DMA at
  32 336.84 samples/s and refills it through TPU3 at one eight-sample half per
  interrupt. The fixed-beacon target scales both timer periods together to
  153 600 samples/s, exactly 128 samples per 1200-baud symbol.
* The mute gate `DTMUTE` is `DR(PG)` (`0x8C030`) bit 3, driven by the periodic
  tone gate `FFF1B1F6`. Transmit-power enable is **not** a CPU port: it is the
  24-bit expander image (`0x140A5` bit 0 = band A, bit 4 = band B, §6.3), which
  the stock band-apply path pushes out on `IOSTB`/`IOEN`.
* GPS data is a MAIN-internal text pipeline, so "the radio's own current fix"
  exists in RAM and is reachable without touching the controller.
* **Keying is traced, not unknown**: `mask → FFF39DFC → FFF44506 (request) →
  FFF44B2B (evaluate) → FFF45C20 (arbiter) → FFF45354/FFF45495 (enter-TX/leave-TX) →
  FFF43026 → FFF6568D → FFF672D4 → FFF6819C → expander` (§6.3). What is still
  open is narrower: which request sources feed the arbiter (CI-V `1C` ingress),
  the expander bit polarity, and the bit→net identity of `VTX_C`/`UTX_C`.

## 8. Reference questions, not a separate work order

1. **TX keying residuals** — the enter/leave path itself is traced (§6.3); three
   things are not, and none of them is "where is PTT":
   a. **Request-source mapping.** `0x11FF0` bit 1 (`0x02`) and bit 2 (`0x04`)
      are written only by `FFF44506`, so every key request funnels through that
      arbiter, but which *sources* it serves is not settled: `0x11FDF` bits are
      written by
      `FFF44506` (bit 4), `FFF449A7` (bit 2, gates `FFF29326`/`FFF447DC`),
      `FFF45354` (bit 3) and `FFF45495`. The CI-V `1C` ingress is still
      unidentified: the only unassigned UART is SCI2 and its RX chain
      (`FFF60B88` → `FFF0BC06`) has no `0xFE`/`0xFD` frame handling, so either
      CI-V lives on an unresolved numeric-ball UART (the `CLIN` row) or it
      enters through `FFF4576C`. Next xrefs: `FFF29326`, `FFF447DC`,
      `FFF4576C`.
   b. **Expander bit polarity.** `FFF6568D` drives `0x140A5` bit 0/4 to 0 while
      the band TX flag is set, but the manual says `VTX_C`/`UTX_C` are
      H = transmitting. An inverter after IC316 and a "power-down" reading are
      both consistent with the firmware; only the schematic (sheet 7/10,
      expander outputs) or continuity distinguishes them.
   c. **Bit→net identity.** That bits 0/4 of the expander map to
      `VTX_C`/`UTX_C` (rather than to an intermediate enable such as the band
      regulator) rests on the manual's per-band description plus the firmware's
      per-band split, not on a traced wire.
2. **Legacy fix writer chain** — current measured-position validity/writers
   are established in GPS-LIVE.md. The older block at `0x13B7E` has getters
   (§6.2), but the *writers* are not: follow `FUN_fff85302`, `FUN_fff855a8`,
   `FUN_fff8556c` and `FUN_fff2A07A` (all call the `0x13B7x` setters) up to the
   sentence handlers `FUN_fff6D71F` (GGA) / `FUN_fff6F905` + `FUN_fff6D4FB`
   (RMC/GSA, which store at `0x283C`/`0x2868`). Also find the `GpsMemory` CSV
   writer to see what MAIN persists per fix.
3. **Link message layer** — `0xFFF8FBAD` (0xFE/0xFD frame reader) → dispatcher →
   the buffer at `0x12050`; that gives both the GPS text message id and where a
   new MAIN-side feature hook belongs. The other end is the display-item code
   path: find callers of `FUN_fff8AFA8`/`FUN_fff8A659` to learn which codes the
   controller requests and how values are formatted per code.
4. **PG4–PG7 nets** — `0xFFF25C31` drives `0x8C030` bits 4–7 around AF/band
   switching; resolve those balls (D9, D15, E14, E13) against the main-unit
   schematic and service manual descriptions.
5. ~~Sample/refill timing proof~~ — **closed** (§6.2a): PCLK = 49.152 MHz;
   TPU8 `TCR=0x29`, period 380 gives 32 336.84 DMA samples/s; TPU3 `TCR=0x2B`,
   period 190 gives 4 042.11 eight-sample refills/s. The DTMF increments agree
   under the stock 14-bit phase convention. Runtime testing is still required
   for the first compare and DMA half-buffer boundary after retuning.
6. **EEPROM driver** — bit-banging loop on P56/P57; needed for any persistent
   APRS settings.
7. **Numeric service-manual balls** (`56 MICMUTE`, `22 VTX_C`, `23 UTX_C`,
   `59 L_AFMUTE`, `63 R_AFMUTE`, `27 DCSFT`, `55 PLAY`, `17/20 PLLSTB`) — resolve
   against the main-unit schematic sheet rather than guessing a port bit.
8. **Task/scheduler structure** — the `0xFFF00400` descriptor and `0xFFF024D3`
   entry; needed before scheduling a beacon task.

## 9. Scope and provenance

* Vendor binaries, the Ghidra project and all generated exports stay in the
  git-ignored `work/` tree; only `tools/rx/*` (two scripts) and this note are
  committed.
* The RX610 hardware manual (R01UH0032EJ0120) and the ID-5100 service manual are
  vendor documents and are not committed; both are cited by section/table above
  so the reasoning can be re-derived.
* Nothing here was obtained by running the updater or touching the radio.
