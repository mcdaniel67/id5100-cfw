# APRS receive

Current status: [STATUS](STATUS.md). Source: `target/modules/aprsrx/`.
The receiver is permanently linked into the integrated MAIN service. It samples
band A's pre-de-emphasis/pre-mute FM discriminator tap AN11 at9600 Hz via
CMT2 -> DMAC3 -> ADC -> DMAC2 and demodulates bounded foreground samples.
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
stops and reports `BUSY`, because that ISR converts on the same ADC unit.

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
its writable reservation. Current state/soak evidence: [STATUS](STATUS.md).

Folded 33-MAC FIR is bit-identical to the original 65-tap direct form on the
paired host/live checks. Preserve those golden/noise tests when optimizing;
loop-pass rate is not an independent timebase. Optional capture buffers and
unbounded drain can change memory/latency materially. Keep per-pass work bounded.

Early searches of the head/DSP queues did not establish an available stream of
raw receive audio. The proven MAIN path is the analog AN11 discriminator tap;
DTCS low-pass inputs and post-de-emphasis/muted speaker audio were poor choices.
Remaining band-B parameterization, calibrated sensitivity/decode-rate comparison,
voice/TSQL coexistence and station history are in [ROADMAP](ROADMAP.md).
