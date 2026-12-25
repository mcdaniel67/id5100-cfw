# Radar and regional receive profiles

## MAIN 1.72 and 1.73 candidates with head 1.27

Tap the APRS home side or F3 APRS to open Last Heard. A steps through
the channels below in either direction, wrapping at each end.
B and the arrows move through the list. The settings channel page also
requests a tune on dial movement. Enter with idle analog FM on A and
APRS disarmed. A matching APRS frequency selects its decoder on entry.
An eligible A frequency elsewhere in 144–148 or 420–450 MHz starts on
channel 1. Leaving or covering APRS requests the original frequency back
unless stock changed the record. Temporary tuning is receive-only.

Radar starts at 10 distance units and expands for the first plot up to
100. Turning A takes over zoom. Empty rings distinguish off-channel A,
GPS wait, no stations, no recent positions and contacts beyond range.

**Evidence boundary.** On 1.71, live reads at 440.800 matched the FM
working record at 122A1, A at 670, B20 and B2C. E8 disassembly shows
FFF27076 reads the working word, FFF43071 queues stock tuning, and the
loop calls FFF43578 after the service tick. The candidate temporarily
changes only the frequency in A's active RAM record and requests that
stock path. It avoids the VFO save routine FFF27A46. A decoder change
requires all four frequencies to match with the request cleared. Host
tests simulate those values, including delayed confirmation, fast turns,
timeout and stock takeover. This does not establish hardware tuning,
persistence behavior on power loss, or analog 9600 reception.

## Installed MAIN 1.71 operation

For MAIN 1.69 through 1.71 with head 1.27, open MENU > APRS and scroll
past Status details. The same settings list opens via MENU from Last Heard.

**Radar** is north up. Dial A cycles 2, 10, 25, 50 and 100 in the radio's
km/mi units. The outside circle is full scale, the inside circle roughly
half. Dial B or the rail arrows select a visible contact. QUICK opens the
displayed contact snapshot and Back returns. The cross is the local fix.
A filled mark means no used digipeater address in the received AX.25 path.
An open mark means a used path entry. This cannot distinguish a transparent
relay. The selected mark gets a larger ring. Marks shrink at five minutes
and disappear at thirty. The display follows the latest packet per station
in the 12-entry Last Heard table. A non-position update removes its dot.
No valid local position means no plotted bearings. Dial selection is by
recency, so arrivals can change the highlighted contact. The head reports
stock touch zones. [Radio pages](DRIVING-PAGES.md) covers the newer
heading, motion, WX marks and touch buttons.

**APRS channel** browses three profiles. Disarm before QUICK to select.
Tune A separately in stock VFO or memory mode. Selection lasts until
changed or rebooted, independent of station Apply/Save. Switching clears
Last Heard. The profile neither moves the VFO nor programs a memory.

| Profile | MHz | Receive path | APRS TX |
| --- | ---: | --- | --- |
| North America (boot default) | 144.390 | Bell 202, 1200 | Existing gates |
| VHF 9600 alternate | 144.350 | Experimental G3RUH, 9600 | Inhibited |
| UHF 9600 alternate | 440.800 | Experimental G3RUH, 9600 | Inhibited |
| AIS ships 1 | 161.975 | AIS (GMSK 9600, no scrambler) | Inhibited |
| AIS ships 2 | 162.025 | The same | Inhibited |

Check local frequency coordination for these channels; listing does not
establish local traffic. The home overlay still yields
to stock when untuned. Both alternates use A regardless of configured
TX band. Only the default allows automatic or manual beacon requests
through the UI and both runner frequency checks.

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
of 60; no false report in noise. On a radio MAIN recorded and sent 20 bursts in 50 s
with none missed and no overruns; decoding on the XIAO has host tests only.
Test any change at ±25 counts with whole-count rounding
and on recorded bursts. The G3RUH channels use the inverse filter and are probably affected
too; that is not checked. This is a hobby display, not a navigation aid.

## Receiver

The service stops RX on a channel change before restarting. CMT2 compare
639 gives 9600 samples/s on the default, 159 requests 38400 on alternates.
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
