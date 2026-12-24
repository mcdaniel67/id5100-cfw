# APRS receive

Source: `target/modules/aprsrx/`.
The receiver is permanently linked into the integrated MAIN service. The
proven path samples band A's pre-de-emphasis/pre-mute FM discriminator tap
AN11 at 9600 Hz via CMT2 → DMAC3 → ADC → DMAC2 and demodulates bounded
foreground samples.
Earlier standalone-module bring-up established CRC-good live reception;
private capture receipts remain under `work/`.

The standalone RAM module remains a development tool, not the install path.
Stop sampling before replacing it: DMA/CMT/ADC hardware outlives a foreground
module and can interfere with stock resource ownership. On the integrated
build use the coordinator contract in [APRS-SERVICE](APRS-SERVICE.md).

## 1. The tap (service manual p.51 + p.54, verified live)

```
IF IC FM_AF_OUT ─R521─┬─ 12k‖3.3n ─ IC119 4066 (FM leg, closed whenever not AM; R_AMC via Q129)
                      └─ node ─┬─ AF filter → IC111 AFMUTE → volume       (speaker path)
                               ├─ 68k ×3 + Q125 Sallen-Key → DTCSIN (AN12/AN1)   ~300 Hz LPF, useless
                               └─ R503 10k ─┬─ R498 100k ─┬─ R905 1k ─┬─ L_WXALT → AN11 (ball A7)
                                       C717 10n      C709 1n     C1202 4.7n   (CPU sheet p.54)
```

- Pre-de-emphasis and pre-squelch-mute discriminator audio. Squelch doesn't
  matter; FM mode does.
- The CPU-pin cap C1202 (missed at first) makes the ladder −15.5 dB at
  1200 Hz and −23 dB at 2200 Hz, with strong sub-300 Hz content (carrier
  wander, quieting steps). Live: idle mean ≈ 307–315 LSB, dev 2–10.
- Band B is `R_WXALT`/AN0 (unit 0). Band B was idle in this session (flat 112).
- All 16 AN balls are wired (no spare pin); the DTCSIN pins are useless for AFSK.

## 2. Sampler (all from a RAM module; no CPU vector)

| piece | setting | evidence |
|---|---|---|
| CMT2 | `CMCR=0x0040` (CMIE, PCLK/8), `CMCOR=639`, start `CMSTR1.STR2`; clear `MSTPCRA.MSTPA14` | **PCLK = 49.152 MHz**: CMCOR 319 measured 19 200 samples/s. CMT units were in module stop, unreferenced |
| DMAC3 | CMI2 (`DCTG=0x03`) → 8-bit fixed copy of `0x1B706` (`0xE3` = b7·ADIE·ADST·CH3) into AD2.ADCSR; reloads, count `0x3FFFFFF` | DMAC2/3 uninitialised in stock. Its decreasing count doubles as the sample clock for overrun detection |
| ADC unit 2 | left as stock (`ADCR=0x04`: software start, PCLK/4, single) | stock's VIN reads interleave. Cost ≤1 sample (slip counter shows 0–5 over minutes) |
| DMAC2 | ADI2 (`DCTG=0x0B`) → 16-bit `ADDRD` → ring `0x1B800` (1024 samples), all reloads | ring + control block live in unreferenced RAM `0x1B700–0x1BFFF` (static power-on garbage, verified) |
| ICU | `ISELR030=ISELR100=2` (DMAC), `IER03.IEN6`, `IER0C.IEN4`, IPR left 0 | both vectors are a bare `RTS` stub, so the CPU must never take them |

32-bit DMAC/ICU/MSTPCR registers read **little-endian** through byte peeks
(`dbg.py peek 0x82000` shows `a4 c2 00 00` for `0xC2A4`); full-width C
access is correct. TPU0/1/2/4–8/11 are stock-owned (TPU1 feeds DMAC1 → DAC0).

Watchdog in `tick()`: if stock rewrites any of the above, it re-arms and counts
`rearms`. If TPU9 (stock band-A tone ISR: TSQL/DTCS/WX alert) is running, it
stops and reports `BUSY`, because that ISR converts on the same ADC unit. "Running"
means its interrupt is enabled (`IER13` bit 4): stock's stop routine `FFF5F414` leaves
the timer itself counting, so `TSTRB` bit 3 stays set after the first tone squelch.

**TX stand-down** (state `TX`, counter `tx_stops` at `+0x6C`): while
`0x12422` bit 7 (TX path) or bit 7 of `0x675`/`0x695` (band keyed) is set,
`tick()` stops CMT2 and both DMA channels before anything else runs. AD2 also
carries `IDET`, and stock's reads of it must not race our conversion starts.
This is not counted as a fault, and nothing re-arms until TX clears (latency
≤ one tick). For the coordinator (`APRS-SERVICE.md`):
`aprsrx_rx_set(0|1)` returns 1 only when the hardware is really
stopped/running. `aprsrx_rx_step(budget)` drains at most `budget` samples, and
overrun detection counts the leftover. `CTL_HOLD` remains a host snapshot aid,
not TX arbitration. Stopping leaves CMT unit 1 powered if CMT3 is in use.

## 3. Demodulator (`target/modules/aprsrx/afsk.c`, integer only)

1. DC block, then a **65-tap FIR**: 950–2450 Hz bandpass shaped to the inverse
   of the §1 ladder. Ladder + FIR is flat across both tones and everything
   below 300 Hz is down >70 dB. Without it the low-frequency swing leaks into
   the correlators and nothing decodes.
2. Mark/space quadrature correlators over a **10-sample window**. The first
   null at 960 Hz ≈ the tone spacing; the 8-sample window failed on
   space-strong signals, which is the common case here because senders
   pre-emphasise and this tap is not de-emphasised.
3. Per-tone peak/valley AGC compared without division (Dire Wolf's idea,
   own code), DPLL at 8 samples/bit (inertia 0.75), NRZI, HDLC, CRC-16/X.25.

Host bench (`make -C target/modules check` → `test_aprsrx`, plus WAVs scored by
`work/direwolf` `atest` on identical samples): equal to or better than Dire
Wolf on raw ADC samples in every scenario, e.g. noise + space −6 dB 39 vs 13 of
40, noise + 1% + pre-emphasis 37 vs 31. 60 s of noise produced 0 false frames.
The SDR recordings of our own beacon (`work/beacon/*.wav`) decode through the
ladder model.

**Cost:** measured on the radio with TPU0's free-running `TCNT` around every
`afsk_sample` (`rxblk.cyc_sum/cyc_n`): **746 cycles (15.2 us) per sample** with
the folded front end, worst sample 3798. Stock main-loop passes drop 1155 → 948
per second, i.e. the module is 17.8 % of the loop. The same measurement with the
original 65-tap direct form is 1341 cycles (27.3 us, 28.6 % of the loop) — the
fold to 33 multiply-accumulates is what bought the difference, bit-identically.
Remaining split: ~160 cycles/sample is bookkeeping around the demod, so the
demodulator is ~90 % of the module. `-O2` on `afsk.c` alone takes it to 673
cycles (13.7 us, 15.8 %); the image is 7536 B without the opt-in 4 KB capture
buffer and 7652 B with `-O2`. These are paired experiment measurements, not a guarantee for every build.

## Integrated contract and remaining work

The receiver is now permanently linked into the integrated service; loading a
standalone RAM RX module is an experiment, not the current install procedure.
The coordinator owns stop/ack/resume around TX. Never load another module over
its writable reservation.

Folded 33-MAC FIR is bit-identical to the original 65-tap direct form on the
paired host/live checks. Preserve those golden/noise tests when optimizing;
loop-pass rate is not an independent timebase. Optional capture buffers and
unbounded drain can change memory/latency materially. Keep per-pass work bounded.

Early searches of the head/DSP queues did not establish an available stream of
raw receive audio. The proven MAIN path is the analog AN11 discriminator tap.
DTCS low-pass inputs and post-de-emphasis/muted speaker audio were poor choices.

### Side selection in the 1.80 candidate

The APRS owner selects one receiver at a time. The coordinator stops and
acknowledges the old sampler before starting on a different band or
profile. With no owner, the sampler remains off. The public ARX1 block
keeps its layout and frame sequence numbering. Its DMA source byte at
`+0x06` describes the last configured sampler.

| Side | ADC start | DMA sample source | Conversion-end route |
|---|---|---|---|
| A | AD2.ADCSR `88090` ← `E3` | ADDRD `88086` (AN11) | ADI2 vector 100, DCTG `0B`, IER0C bit 4 |
| B | AD0.ADCSR `88050` ← `E0` | ADDRA `88040` (AN0) | ADI0 vector 98, DCTG `09`, IER0C bit 2 |

The Renesas RX610 hardware manual R01UH0032EJ0120 tables 10.4 and 12.4
and section 23 provide the interrupt, DMA and ADC mappings. Stock
`FFF5F501` uses AD0 on band B to read AN0 or AN1 with ADCR = 4. The
candidate requires AD0 powered, software-start single conversion, a
free route, and priority zero. It programs no AD0 mode or priority.
Stop disconnects the selected DMA path and restores the idle AD0
channel when the sampler still owns it. The stock audio and TX
exclusions remain shared across both sides.

Host MMIO tests cover both routes, 9600/38400 sample rates, resource
refusal and release after ownership changes. Band B still needs live
sampling and independent RF packet evidence. Measure delivered versus
elapsed counts, RSSI and squelch behavior on both halves, and decode
rate during stock AD0 activity. Compare both VHF and UHF at 1200 and
9600 where test signals are available. See [ROADMAP](ROADMAP.md).

## Known bug: a leftover sampler latches RX_FAULT

**Symptom.** Found 2026-12-13 on MAIN 1.82-E00, with the XIAO KISS
bridge wired to CP317/CP322/CP326. After the radio was moved, APRS
entry showed `Need idle FM VFO or MR` on both A and B. The error
survived a full DC power pull. With the receiver latched, the
ID5100RX bridge has no frames to forward.

**Evidence** (read-only RTS05 peeks; logs are
`work/sci4-review/aprsdiag-*.log` and `rxregs-*.log`):

| Read | Value | Meaning |
|---|---|---|
| Runner `1C310` phase/fault | `05`/`08` | `BEACON_PHASE_FAULT`, `BEACON_FAULT_RX` |
| CMSTR1 `88010`, CMCR2 `88012` | `0000`, `0000` | Sample timer stopped |
| D2C+7 `82417`, D3C+7 `8241F` | `01`, `01` | Both DMA channels still enabled |
| ISELR030 / ISELR100 / IER03 / IER0C | `02`/`02`/`50`/`10` | Side-A DMA routing still set |
| ARX1 `1B706` (adcsr) | `00` | `hw_start` has not run since the last reset (it writes `E3`) |
| MOD_PTR `1C00C` + `1D000` image | `0001D000`, SHA matches `kissrx.bin` | RAM survived the power pull byte for byte |

At 16:50, before the move, the same runner block read phase 0 and
fault 0 with the KISS module loaded. The KISS module only uses
`1D000–1D560` and never touches CMT, DMA or the ICU.

**Mechanism (confirmed in code).** Some sampler hardware state
survives a restart that clears the receiver's software state:

1. `integrated_reset` zeroes `1B700–1B780` and the RX `.bss`, so
   `sampler_active = 0`. Stock startup stops CMT unit 1.
   DMAC2/3 and the ICU routes are left as they were.
2. The coordinator starts with `SERVICE_RX_UNKNOWN` and calls
   `rx_set(0)`. `aprsrx_rx_set(0)` only calls `hw_stop` when
   `sampler_active` is set, so nothing disables the DMA channels.
3. `hw_stopped()` requires both channels off. It returns 0, and
   `service.c` latches `SERVICE_RX_FAULT`. By design that latch only
   clears on reinitialization, and the same restart reproduces it.
4. `RESOURCE_FAULT` then becomes `BEACON_FAULT_RX` in `beacon_run.c`.
   `quiescent()` fails, so `can_tune()` fails and APRS entry refuses
   on every side.

**What the power test established.** RAM and DMA state survived a
radio DC pull with the XIAO powered. Removing both supplies for 10 s
cleared the fault. We did not isolate either signal wire or measure
off-state current. The bridge application disables GPIO11 (D6) and
floats it after startup. Boot output remains possible. Neither the
original restart trigger nor a specific back-power path is established.
After that, `MOD_PTR` read 0, runner phase and fault read 0, ARX1 read
ctl 1, state 1, adcsr `E3`, CMSTR1 `0001`, CMCR2 `00C0`, and the
receiver decoded frames.

**Workaround.** Remove XIAO power and radio DC together. Clearing the registers over the debug link
does not clear the latch by itself, because `s->rx` stays
`SERVICE_RX_FAULT` until the next restart.

**Recurrence and candidate fix (2026-12-14).** On 1.82 the runner again
read 05/08, both DMA enables were set, CMT2 was stopped, and the link0
RAM header remained at 1D000. The live descriptors matched side A:
D2 source 88086, reload destination 1B800, D3 source 1B706, destination
88090. The XIAO reported no link commits since its own restart.

The integrated receiver now checks both channel enables, trigger and
address pairs, reload destination, stopped timer and interrupt routes
before releasing a leftover sampler at init or stop. Foreign descriptors
and a running timer fail closed. The regular platform entry already
clears the module pointer. The post-QUICK integrated reset now clears it
too, so a surviving module cannot run with stale peripheral state.

Host MMIO tests cover both sides, a changed source, a running timer,
and preservation of CMT3. The isolated RX GCC 15.2.0 service build with
1.82 options and private includes from work/back-182 passed at eb9599e
plus local changes. Payload SHA-256
`d2146c85169946fbb9b19e047e926c09af22483b96a3ad442afd00b53fd39fe9`.
The service build includes the same generated memory and regional includes
as 1.82. The separate installation receipt is kept privately.

**Live RAM recovery on MAIN 1.82.** No power cycle was required. The
924-byte one-shot in private work/duplex/recover.c ran at 1E450, after
the link0 shadow and below permanent RX state. It checked the installed
service pointers, owner off, inactive TX, disarmed runner fault 05/08,
stopped timer and exact side-A DMA signature. It ran the new sampler
cleanup and reinitialized only the APRS service coordinator after
verifying the stop. The utility returned zero. Both DEN bits, ISELR030
and ISELR100 read zero. The service reported 01/03 (off, mode) while
the runner still showed 05/08. The normal DISARM acknowledgement then
returned phase and fault to zero. This tests the stop against real stale
hardware. Startup and off-state power behavior are separate checks.

## Shared discriminator sampler

The [RX610 sampler](../target/rx_sampler.h) owns CMT2, the ADC routes,
DMAC2/3, the ring geometry and the stopped-timer recovery signature. Compile
it once in the receiver binding. A future decoder should share that binding
and its single coordinator. Instantiating the driver in another translation
unit would duplicate its ownership state for the same hardware.

The binding selects the side and either 9,600 or 38,400 samples/s, then
consumes a bounded window from the ring. Use the conversion write address
for available samples and elapsed timer triggers plus pending samples for
loss detection. On loss APRS skips to the writer and drops the partial
frame. Squelch pre-roll, level statistics, capture, demodulation and ARX1
status are APRS consumer behavior. The command byte at ARX1 +6 remains the
DMA source on both sides. Stop acknowledgement still gates the beacon and
phone TX paths.
