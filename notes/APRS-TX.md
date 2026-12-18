# APRS transmit path and ABI

Source: `aprs_packet.c`, `aprs_fixed.c`, `rx_target.c`, `beacon_run.c`.
Current [service](APRS-SERVICE.md), [GPS](GPS-LIVE.md).
Addresses below are hexadecimal for the pinned stock E8 MAIN image.

## Proven stock route

Request `FFF44506(1)` **every operating-loop pass** -> wait keyed
(`12422` AND `65C` bit7, sequencer `11FDD=0`) -> stock route `FFF1B65A` ->
validate route -> dynamic frame begin -> refill -> cleanup `FFF1B545` ->
request `FFF44506(0)` until stock release. One request alone keys briefly and
stock unwinds it; per-pass assertion is necessary.

Stock route-ready checks: E686 bit6, AD09 bit4, DTMUTE port bit3, tone id
10319 <=15, 1034B nonzero, 880C4 bit7, TPU periods 189/379. These are predicates,
not permission to force those registers. `8C030` bit3 (DTMUTE) is stock's
single-writer signal, recomputed each pass. **Never write it directly.**
A generic tone start or a keyed indicator alone did not produce audible APRS;
using the stock routed DTMF path yielded independently decoded RF.

`FFF45354`/`FFF45495` enter/leave TX are not public substitutes for the arbiter.
`11FEE` is an evaluate-now handshake, not a busy flag. Per-band 675/695 keyed
flags can reflect transitions rather than the measured steady-state predicate.
The channel-busy gate uses **685/6A5 bit7**, not those keyed flags.
Stock VFO frequency is 670+20*band, with band selected by FFF45941.

## Callable ABI

R1..R4 arguments, R1 return; narrow values use low byte/word, not the
decompiler's misleading shifted representation. R1..R5 and R15 are scratch;
keep live values only in R6..R13 across stock calls. Stack is 4-byte aligned.
Resident interrupt dispatcher saves additional registers and supplies RTE;
called app handlers use normal ABI. Verify each trampoline and replay.

| Entry | Contract |
|---|---|
| FFF44506 | void request(uint8_t assert); never assume a return status |
| FFF45941 | uint8_t selected TX band |
| FFF1B65A / FFF1B545 | proven route entry/cleanup |
| FFF44B2B | stock keyed evaluator; consumes handshake, not a pure read |
| FFF242CD / FFF24628 / FFF246B5 | stock tone transport; retain stock sequencing |

Reproduce ABI evidence with `research/main/glue_abi.py` and
`research/main/tx_request_acceptance.py` over private listings. Older manual/CI-V
trigger experiments were not the current permanent service contract.

## Packet and sample path

AX.25 addresses, UI control 03/PID F0, APRS uncompressed position, FCS,
bit stuffing and NRZI are built on-radio from validated position. Defaults
are placeholder NOCALL-0 > AP5100 via WIDE1-1 with an empty comment; arm and
TX require configuring a station in MENU > APRS. Never transmit with the
placeholder or another operator's identity. Internal coordinates are degrees
+ thousandths-of-minute; round to hundredths with carry. Unverified altitude
is omitted. NOFIX is disabled for the integrated live-GPS runner.

TPU8 TGI8A supplies one 16-bit DMA sample/event; TPU3 TGI3A refills eight
samples/IRQ via application handler FFF001E8, stock FFF2451B. Source flag
8707A bit0. Periods change 189->39 and 379->79, keeping the ratio; resulting
sample rate 153600 Hz, 128 samples per 1200-baud symbol. Retain executable
word swapping separately from constant data. Refill drains a centered half,
self-disarms on TX loss and restores timers on finish/abort.

Staged slot uses 1C480 metadata, packed NRZI 1C500, frame 1C600; scratch
1C680. Validate publication magic, source/fix, bounds, symbols, checksum and
freshness before starting. Clear a spent slot; no automatic replay.

APIX at 1C450 is 24 bytes: magic, rev1, flags, then fixed-begin/ready/
staged-begin/abort pointers at +8/+C/+10/+14. Check cave range, not assumed
word alignment: RX functions can start at odd addresses. New RAM modules use
this record, never build-specific function addresses. Integrated ownership
still comes from the coordinator; API existence does not authorize keying.

## Evidence and unresolved calibration

Fixed and staged frames were decoded over RF with SDR/Dire Wolf; baseline
1.42 measured GPS reached APRS-IS through an independent gateway. Current
count and soak gaps are in the roadmap; local completion does not mean
delivery of every packet.
An overloaded nearby SDR can hide correct modulation. Earlier bench used
coax-only receive input and low manual gain; reproduce the actual current
setup instead of assuming that setup still exists.

Nominal DAC amplitude or measured FM RMS is not a calibrated deviation figure.
IC103 service-level encoding/full-scale and stored FMS/MCT values are not
qualified. Do not modify service calibration/EEPROM to chase an assumed level.
Use owner-authorized dummy-load bursts and independent decode for new paths.
