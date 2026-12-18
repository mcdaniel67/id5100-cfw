# Integrated APRS service

Source: `target/service/` plus
`target/beacon_run.c`; tests in the same directory. The firmware stays C/RX
assembly. The supported build is [platform-integrated](../patches/README.md).

## Ownership and timing

Stock QUICK update check completes before private initialization and the
platform gate. `integrated_reset` clears private state and initializes RX
initialized data/BSS; SVC1 readiness is published after initialization.

CMT0 is the qualified 100 Hz clock (10 ms resolution), independent of RX's
CMT2. PCLK 49.152 MHz /512, CMCOR 959, CMCR 00C3. Registers
88000/88002/88004/88006; ICU 8701C/8711C/87203 bit4, priority 87304.
Resident wrapper supplies register saves and RTE; application handler slot
FFF00070 uses normal C ABI. Never change the protected wrapper.
`clock.c` validates vector, route, enable, priority and ownership on reads.
Warm reset can retain our ICU state while zeroing CMT registers: only that
qualified idle signature is reclaimed. Unknown/active owners fail closed.
Long interrupt masking can lose ticks; wall-time/load qualification remains.

`aprs_service_step` snapshots stock/runner ownership, confirms RX hardware
stopped before permitting TX, advances the runner, snapshots again, and
resumes RX only after release and stock ownership clear. RX drain is bounded
to 64 samples/pass. Failed stop/start latches a resource fault; partial start
failure immediately attempts stop. CTL_HOLD is not ownership acknowledgement.

## One pending opportunity

- Compiled interval 180000 ms, channel 144390000 Hz +/-200; station defaults
  in `aprs_packet.c` are placeholder NOCALL-0 with an empty comment, and arm
  and TX require MENU > APRS station configuration. Boot is disarmed;
  explicit command byte A/D at 1C3F8.
- Due creates one pending flag, not a cached packet or FIFO. Waiting preserves
  RX whenever otherwise eligible and does not increment old skip counters.
- Gate order: selected frequency, stock voice/mode/resource idle, BOTH bands'
  carrier bits, coherent measured GPS. Waiting exposes the first inhibition.
- Clear qualification is 500 ms plus 0..500 ms timer/pass jitter. Rebusy or any
  inhibition resets it; no timeout forces TX. Jitter is contention spreading,
  not cryptographic entropy or a claimed vendor algorithm.
- READY asks the coordinator for RX stop/acknowledgement. Gates and fresh GPS
  are checked again, then packet is built immediately before requesting TX.
- Successful release schedules the next full interval. No catch-up burst.
  Disarm cancels pending; an active bounded frame may finish. Faults latch
  disarmed and clear pending. Signed deadlines assume gaps <2^31 ms; elapsed
  fields use uint32 wrap arithmetic.

## Runner ABI and bounds

RUN1 timed revision **4**, 80 bytes at 1C310..1C35F; service starts 1C360.
Prefix is `beacon_status`; diagnostic passes remain loop counts, timers use ms.
At +56/+60/+64: now/key-start/progress. +68/+72/+76: pending-since,
clear-deadline,last-local-TX. Flags 10/20/40 hex = pending/clear/ready.
Reserved u16 +54 is NONE/CHANNEL/GPS/FREQUENCY/VOICE/CLEAR/RESOURCE (0..6).
`combined.py status` understands revisions 3/4; front panel requires current ABI.

Key/route deadlines 250 ms; stream absolute limit 1800 ms independent of ISR
progress; initial/running ISR stalls 150/20 ms. TX request/route/release details:
[APRS-TX](APRS-TX.md). `layout.h` checks clock/UI/cookie boundaries.

## Verification and remaining work

Service fixtures run actual packet/core/refill code: busy/rebusy, clear timing,
GPS loss/recovery, latest-position use, wrong frequency/voice, disarm, wrap,
clock/resource faults, stop-before-request and resume-after-release. Run
`make -C target/service check`; host-only subset is `host-check`.

Live baseline proves clock recovery, repeated TX/RX and RF-to-APRS-IS delivery;
the owner has confirmed successful multi-day driving. Recorded drive/soak
receipts, opposite-band gating, screen transition, GPS recovery and voice/mode
changes remain device checks. Private staged-packet freshness still uses the
platform pass counter; external staging is not a production manual-beacon API.
Saved settings and Beacon Now are implemented; their remaining persistence and
acceptance checks are in the roadmap. RAM page/tick modules cannot replace this
permanent runner/input hook.

## Settings coordination

The settings feature reserves `0x1C800..0x1CBBF` for settings/journal state,
`0x1CBC0..0x1CBFF` for FCU context and `0x1CC00..0x1CFFF` for the editor.
A pending Save inhibits new RX/TX work and waits for RX_OFF plus disarmed,
idle stock/custom TX state before starting. In-flight journal operations keep
progressing to completion or bounded cleanup; clock/runner/coordinator faults
abort the store. Beacon Now uses a separate pending flag, never AUTO arming,
and shares fresh GPS/channel/voice gates and a 30-second post-TX rate limit.
Hardware evidence: [SETTINGS-STORAGE](SETTINGS-STORAGE.md#private-aprs-store-installed-one-hardware-save-verified).

## Background TX on the configured band

Current TX requires the configured APRS band to match the stock TX selector,
so a beacon waits in TX BAND while the other VFO has focus. Desired behavior
in dual VFO is one pending beacon on the configured band while leaving the
operator's VFO selection intact. Keep the existing channel, GPS, voice and
RX-pause checks. A repeat beacon must go through channel arbitration again.

Static evidence: FFF45941 reads 11FEC bits 7/6 as a stock TX override when
bit 7 is set. FFF4576C also owns those bits and synchronizes per-band
flags at 675/695. The stock TX evaluator at FFF45D3C compares the selected
band with 11FDF bit 1 and waits for the sequencer. Treating any of those
bytes as an independent band control could race stock voice PTT. Do not
borrow them directly.

Before enabling background TX, trace the stock per-band request and release
on a dummy load. Prove the configured band is confirmed before modulation,
other-band voice gets priority, and focus survives successful release,
abort, timeout and a user band change during the attempt. If stock offers
a per-band request that leaves focus alone, prefer it to synthetic front
panel events. Leave single-VFO operation gated until separately verified.

Passive dual-VFO capture confirmed home class 03/04 and 1397B bit 6
track A/B focus. The stock override at 11FEC stayed zero through the
switches. FFF0F199 reads that focus bit and feeds the fallback selector.
This separates focus from the override in idle RAM. It does not establish
a safe way to claim the override during a transmit sequence.

## Mic PTT precedence

Passive capture showed the stock `11D3B` mic latch transition 00→01
together with TX state 00→C0. 1.54 uses the latch before keying and during
REQUEST/ROUTE/STREAM. When voice intervenes it stops APRS modulation and
cleans up an entered route. It leaves the shared PTT request to stock
while the mic is held, then waits for TX and the stock sequencer to clear.
A missed GPS snapshot at route time now uses the same release phase before
retry. Simulated voice preemption in all three phases and RX recovery
passed; real RF/voice handoff still needs the dummy-load check.
