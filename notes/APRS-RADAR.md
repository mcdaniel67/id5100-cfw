# Radar and receive channels

## Radar

Tap **Radar** in Last Heard or MENU > APRS. The cross is the local fix; without one nothing is
plotted. The outer ring is full scale, the inner about half. It starts at 10 miles or km and grows for
the first plot, up to 100; dial A then sets the scale by hand. Dial B or the arrows pick a station and
QUICK opens its details. Tapping a dot does nothing: the head has no zones there.

A filled mark was heard direct, an open one through a digipeater. The selected mark has a larger ring
and, if the station sent them, a course line and speed. Weather stations are larger hollow circles.
Marks shrink at five minutes and go at thirty. It plots the twelve stations in Last Heard, so picking by dial
follows the newest first and can move when a packet arrives.

## Channels

The dial of the APRS side steps through these on Home and in Last Heard, wrapping at each end; the
settings row APRS channel does the same. A [channel bank](APRS-DIAL.md#optional-channel-bank) replaces them.

| Channel | MHz | Receive path | APRS TX |
| --- | ---: | --- | --- |
| North America (default) | 144.390 | Bell 202, 1200 | Existing gates |
| VHF 9600 | 144.350 | Experimental G3RUH, 9600 | Inhibited |
| UHF 9600 | 440.800 | Experimental G3RUH, 9600 | Inhibited |
| AIS ships 1 | 161.975 | AIS (GMSK 9600, no scrambler) | Inhibited |
| AIS ships 2 | 162.025 | The same | Inhibited |

APRS starts on idle analog FM only. It changes the frequency in the stock working record in RAM and
asks stock to tune; no memory or VFO is saved, and leaving puts the original back
([how](APRS-DIAL.md#tuner)). A decoder starts only once the radio reports the new frequency.
Check local frequency coordination; a listing does not mean there is traffic. Only the default lets a
beacon through, checked in the UI and twice in the runner.

## AIS ships

Channels 4 and 5 receive ship reports (marine 87B and 88B; ships alternate between
them, so either one shows the same traffic at half the rate). MAIN records and the XIAO
decodes, so ships need the XIAO; the radio's own Last Heard and Radar do not show them.

**In MAIN** (`target/ais_tap.h`, `target/modules/aprsrx/aprsrx.c`): on a ship channel the
9600 decoder is off and the store of received frames holds a ring of 1280 samples at
38400/s, 8 bits around the measured level. When signal strength rises 70 counts above the
channel's own noise, 800 more samples are taken after the 480 already there and the ring
waits for the link, which sends it as five `LINK_T_BURST` frames (about 90 ms). A burst
that comes meanwhile is counted and lost. A steady carrier is recorded once. Leaving the
channel empties the store before the packet decoder uses it again.

**In the XIAO** (`main/ais_rx.h`, `main/ais_burst.h`): a sequence decoder in integers keeps
the 64 likeliest bit sequences and compares the wave each would make with the samples. A
message with a good FCS and a position (types 1–4, 9, 18, 19 and 21) is rewritten by
`target/ais.h` as a local APRS item named by its nine-digit MMSI, for example
`)477553000!4734.97N/12220.75Ws051/000Ship moored`, sent by `AIS` with path `NOGATE`. The
phone page and KISS apps then take it like any other object, and an IGate that honors
NOGATE leaves it out. Ship names travel in messages 5 and 24, which carry no position and
are not used yet. Message 5 is longer than the recording.

**Why not in MAIN:** real bursts are 20–32 ms long at only ±24–27 counts. The three RC
nodes on AN11 take 35 dB off at 4.8 kHz, so the 13-tap inverse filter of the 9600 decoder
lifts ADC rounding noise over the data; it read none in several minutes. The training and
flag of recorded bursts fit the RC model with 96–98 % of the variance explained.

**Checked:** on six complete recorded bursts, cut to the 1280 samples MAIN sends, the
decoder reads five, with positions that fit the area. Simulated bursts at ±26 counts: 60
of 60; no false report in noise. On a radio, on side B, MAIN recorded and sent 20
bursts in 50 s with none missed and no overruns; decoding on the XIAO has host tests only.
Test any change at ±25 counts with whole-count rounding
and on recorded bursts. The G3RUH channels use the inverse filter and are probably affected
too; that is not checked. This is a hobby display, not a navigation aid.

## Receiver

The service stops RX on a channel change before restarting. CMT2 compare
639 gives 9600 samples/s on the default, 159 gives 38400 on the others.
The demodulators share scratch space and the HDLC/FCS ring. A modem
change clears only the front end and partial frame, keeping sequence and
counters. The 13-tap inverse filter approximates the three RC nodes in
target/modules/test_aprsrx.c. A transition steers symbol timing, followed
by self-synchronizing descrambling (delays 12 and 17) and NRZI decoding.

The synthetic test uses AX.25 UI frames, bit stuffing, NRZI, scrambling,
both polarities, varying sample phase and nominal or ±0.1% clock offsets.
The simulated input is rectangular ±160 ADC counts before the ladder,
without added noise or transmitter pulse shaping. Do not infer real
sensitivity from this result. Hardware checks must measure CMT/DMA rates,
sample loss, backlog, actual discriminator bandwidth and real packet CRCs.
Existing host WAV export assumes 9600 samples/s and is unsuitable for
interpreting fast-mode captures without correcting the sample rate.


## Offline 9600 transmit fixture

`target/g3ruh_baseband.c` scrambles the packet builder's packed NRZI
stream and filters signed levels at 16 samples/symbol. It is deliberately
outside the radio TX dispatch. The host fixture accepts an optional output
filename for signed 16-bit little-endian mono samples at 153600 Hz.
Decimating by four for Dire Wolf atest -B 9600 -F 0 recovered the test
packet with no bit repair. No RF level, occupied bandwidth, analog route,
ISR deadline, off-air reception or on-radio 9600 TX is established.
Both alternate profiles remain receive-only.
