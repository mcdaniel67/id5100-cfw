# ACARS airband receive

Side lane, receive only. Status: the CMT3 + DTC sampler runs on MAIN at
9600 samples/s, but **AN11 carries no AM audio**, so in-radio ACARS decoding
needs a different audio source (bench, 2026-12-07). The laptop-fed path is the
working option. No real airband frame has been decoded yet. Work order: [ROADMAP](ROADMAP.md).

## What it is

ACARS (ARINC 618) is 2400 bps MSK on AM airband channels near 129-131 MHz.
Frames carry mode, aircraft address (registration), label, block id and text;
downlinks (block id 0-9) start the text with a 4-char message number and a
6-char flight id. Characters are 7-bit ASCII with odd parity, LSB first.
ADS-B (1090 MHz) is outside the radio's receive range.

## Pieces

| Piece | Path | Runs on |
|---|---|---|
| Decoder, integer only, ~1.2 KB on RX | `target/acars/acars.c` | host now; MAIN later |
| Laptop decoder (stdin audio, JSON out) | `target/acars/acars_host.c` | host |
| Head page, RMU1 RAM module (2.8 KB) | `target/modules/acars/` | MAIN RAM |
| Feed over the debug link | `tools/acars/push.py` | host |

Decoder: mix to 1800 Hz, 7-tap complex low-pass, cross-product discriminator,
integrate-and-dump at all four bit phases. Bit-to-tone convention is not
assumed: each phase runs a "tone is the bit" and a "tone change is the bit"
chain, and sync accepts either polarity; `encoding` in the output records which
one decoded a real frame. BCS is checked as CRC-16/KERMIT in either byte order;
both choices need confirming on real traffic.

## Host evidence (synthetic, `make -C target/acars check`)

Both conventions, both polarities, every start phase, ±150 ppm clock error,
back-to-back frames, BCS rejection. 52-character frames, 40 per point:

| SNR | flat audio | AN11-like tilt | tilt + EQ |
|---|---|---|---|
| 9 dB | 27/40 | 0/40 | 4/40 |
| 12 dB | 39/40 | 0/40 | 26/40 |
| 15 dB | 40/40 | 0/40 | 39/40 |

"Tilt" is two RC poles at 500 Hz, approximating the AN11 ladder in
[APRS-RX](APRS-RX.md). Without the optional inverse-RC equalizer nothing
decodes, so any in-radio path needs equalization as APRS RX did.

## Demo path (laptop decodes, head displays)

Radio audio out → laptop audio input → `acars_host` → `push.py` → page.
Band A tuned by hand to a local ACARS channel in AM. The page reports
"Decoder: laptop feed"; it is not in-radio decoding. `--selftest` writes three
entries labelled SELFTEST to check the page and link without airband audio.

## In-radio experiment (`target/modules/acarsrx`)

RAM module (RMOD, page + tick, 5.8 KB). Host-tested only; never run on MAIN.
Register facts are from the RX610 hardware manual R01UH0032EJ0120 rev 1.20
(SHA-256 `b1a2dc12…354d`, kept outside git): CMT p.588, DTC chapter 13,
ISEL semantics 10.4.3.

- CMT3 at 9600 Hz → CMI3 (vector 31) → DTC writes `0xE3` to AD2.ADCSR.
  ADI2 (vector 100) → DTC copies ADDRD into a 256-word ring. Both records use
  repeat mode with DISEL 0, so ISELR stays 01b and the CPU is never
  interrupted; IPR stays 0 as a second guard.
- DTCVBR must be 4 KB aligned, so the vector table base is the module base
  `0x1D000`; `acarsrx.ld` pins the vector words at `+7Ch` and `+190h`.
- The integrated receiver ignores this hardware: it only stops a sampler on
  CMT2/DMAC2/DMAC3. The tick yields instead whenever that receiver owns AD2,
  band A sits on 144.390 MHz, any transmit is active, or the host clears ctl.
  It never clears a DMAC routing it did not set.
- The tick drains up to 96 samples per pass, applies the two-stage AN11
  equalizer, and counts gaps longer than the 26.7 ms ring. The page and
  `tools/acars/inradio.py status` show the AN11 level, so an AM-mode capture
  answers whether airband audio reaches this tap at all.
- **Stop before unload.** The DTC keeps reading this image's vector table.
  `tools/dbg.py load/unload` refuse while DTCST is set; power-cycle otherwise.

### Bench result, 2026-12-07 (MAIN 1.58-E00, module SHA-256 `65327c49…09ab1`)

Receive only, RAM only; captures are private under `work/acars-bench-2026-12-07/`.

- First load: CMT3 ran and IR031 stayed set, but both DTC records were never
  written back. Stock keeps the **DTC in module stop** (MSTPCRA = `6F070FFF`,
  b27 set). The module now clocks the DTC on start and restores b27 on stop.
  IPR stays 0; DTC activation does not need it (manual 10.4.4 (2)).
- Sampler on NOAA FM: 20 840 → 66 363 samples in 4.74 s = **9604/s**, no gaps,
  never behind. AN11 idle mean 301 (aprsrx measured 307-315).
- 131.550 MHz AM with audible ACARS bursts: no sync in 90 s; deviation 6-9.
  Frozen 256-sample snapshots (sampler stopped, then dumped):

  | Snapshot | mean | RMS | 300-1000 Hz | 1000-2000 Hz | 2000-3000 Hz |
  |---|---|---|---|---|---|
  | AM, squelch open (hiss) | 205 | 9.8 | 46 | 12 | 5 |
  | AM, squelch closed | 207 | 10.5 | 42 | 17 | 6 |
  | FM 146.000, empty | 327 | 12.1 | 77 | 41 | 14 |

  AM mode moves the node's DC level (301 → 206) but carries no receiver audio;
  FM shows discriminator noise in the same bands. Band B's AN0 tap is the same
  discriminator type, and the remaining AN inputs are used (APRS-RX), so an
  in-radio decoder needs a hardware audio tap. Stop, unload and the register
  restore were verified on the radio afterwards.

### Bench procedure (receive only, RAM only)

1. Confirm no other session or tool holds the debug port.
2. `make -C target/modules build/acarsrx.bin`, then
   `python3 tools/dbg.py load target/modules/build/acarsrx.bin`.
3. Band A on NOAA weather (FM). `python3 -m tools.acars.inradio status --elf
   target/modules/build/acarsrx.elf --watch 2`: expect "running", samples
   rising by ~9600/s, small gap count, level deviation rising with audio.
   If samples stay at 0, stop: DTC activation is not happening.
4. Band A on a busy ACARS channel in AM. Watch deviation during the bursts
   you hear, then frames. Record level figures either way.
5. `python3 -m tools.acars.inradio stop --elf ...`, then `dbg.py unload`, then
   power-cycle to return the DTC and ICU registers to reset values.
