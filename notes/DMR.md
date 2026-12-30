# DMR group calls

## What works

| Check | Evidence |
|---|---|
| Tune and restore | Two side A round trips using the dial counter. The radio confirmed 440.725 MHz, then 144.390 MHz. Saved settings matched. Physical knob and label checks remain open. |
| Record and read | Both 2560-sample clips passed two identical cable reads. Each took 14.7 seconds to retrieve at 9600 baud. |
| Off-air identification | Neither clip had repeated repeater sync. A separate 120-second watch saw no busy indication. Coverage and live call IDs remain unverified. |
| Decode offline | Synthetic headers and terminators passed through the C sampler, simulated cable and host decoder. Both slots and polarities are covered. |

The next useful recording is an independently labelled repeater group call.
Compare the slot, color code, source and talkgroup with a known receiver.
A quiet interval cannot establish whether the repeater is in range.
There is no live caller display, speech decoder or DMR transmitter.

## Receive bench

The optional `--dmr-capture` MAIN build adds **DMR RX** after the two ship
channels. It uses the standard list and cannot be combined with a custom
bank or a final release. The test frequency comes from the
[PNW Digital Ruston site listing](https://pnwdigital.net/sv/siteinfo2.php?site=15).
The expected color code is 1. The decoder reports the observed code.

1. Leave AUTO off. From Home with APRS active on A at channel 1, turn A
   one click backwards. Look for **APRS 6 440.725 DMR**. B skips this entry.
   The firmware blocks APRS TX on this channel. Stock microphone PTT can still
   transmit FM. Leave it alone during reception.
2. With only one program using the cable, request a clip. Omit
   `--wait-busy 60` for an immediate sample including background noise.
3. Return one click forward to APRS 1 after the file is saved. The bench
   channel is excluded from automatic session saves.

```sh
python3 -m tools.dmr_capture --wait-busy 60 -o work/clip.wav
python3 -m tools.aprs.dmr_calls < work/clip.wav
```

Each request collects 2560 consecutive 8-bit samples at 9600 Hz (267 ms).
The cable takes seconds to retrieve each clip, so there are gaps between
requests. A busy indication only means squelch opened. By the time a host
request arrives, the header may already have passed.

The recorder temporarily uses the radio's APRS frame storage and hides its
address from frame consumers. It leaves the AIS handoff idle. The receiver
records against one fixed DC reference, clips signed deviations to −128…127
and stores them biased by 128. On a receiver reset, overrun or channel exit,
the recorder discards the clip. The host checks the channel and TX state,
requests one recording, verifies its generation and compares two reads
before saving. See `target/modules/aprsrx/dmr_capture.h` and
`tools/dmr_capture.py` for the receiver control block handshake.

## Offline decoding

From the product root, feed one continuous discriminator clip to the decoder.

```sh
python3 -m tools.aprs.dmr_calls < snapshot.wav
python3 -m tools.aprs.dmr_calls --repair-one < snapshot.wav
python3 -m tools.aprs.dmr_calls --dibits < sliced.txt
python3 -m unittest discover -s tests -p 'test_dmr*.py'
```

Use mono 16-bit PCM WAV at 9600, 19200, 24000 or 38400 Hz, or raw signed little-endian
16-bit samples at 9600 Hz. For sliced input use air-order digits 0–3, with
one `?` per missing symbol. Start a new input after a gap of unknown length.
Do not concatenate radio snapshots.

Each JSON line describes one observed burst. For example, a synthetic header
on slot 1 from radio 123456 to talkgroup 91 produces

```json
{"offset": 66, "event": "header", "slot": 1, "color_code": 7, "source": 123456, "talkgroup": 91}
```

The offset counts dibits from zero to the first SYNC dibit. A `terminator`
may repeat during hang time or appear without a header. Neither event tells
you whether someone is still speaking. Exit status 1 means no verified event,
including when a short snapshot misses the header. Invalid input returns 2.

## Recorder interface

The host requires NI7O4, a settled A-side channel 6 with profile flags
`04`, the expected live frequency and an idle, disarmed transmitter.
The [reader](../tools/dmr_capture.py) and [recorder](../target/modules/aprsrx/dmr_capture.h)
share these big-endian fields relative to ARX1 at `0x1B700`.

| Offset | Meaning |
|---|---|
| `+40` | 32-bit clip address in the frame store |
| `+44` | 16-bit sample count, 2560 when complete |
| `+46` | State 4 idle, 5 recording, 6 ready |
| `+47` | Host sends one `D1` request from idle or ready |
| `+4C` | 32-bit generation, incremented on completion |

Offsets are hexadecimal. Require ready with the next generation before
reading. A cleared request byte alone does not confirm completion. The
reader rejects an interrupted capture and never retries a lost write.

## Capture limits

The standalone APRS RAM module supports `tools/aprsrx.py snap` at 9600 Hz.
The integrated service calls the sampler directly and skips the module's
HOLD handler. The host refuses that snapshot before writing to the radio.
Reading a moving DMA ring over serial can mix several revolutions.

At 38400 Hz the 1024-sample ring spans only 26.7 ms, shorter than the
30 ms between adjacent SYNC starts. Two complete bursts with preceding
CACH need 60 ms, or 2304 samples at this rate even with perfect alignment.
Use a longer continuous recording for the fast sampler. The 9600 Hz ring
covers 106.7 ms. It can still miss a header or start partway into a burst.

## Evidence and limits

Two adjacent repeater data bursts must agree on polarity and color code.
Both need exact SYNC and slot type parity, plus valid CACH TACT words
indicating alternating slots. Each reported burst must independently pass
the product code and masked Reed–Solomon checks and carry a standard group
voice message with the privacy flag clear. By default all checks are exact.
With `--repair-one`, a single failed product-code row and column identify
a candidate bit to flip. The separate reserved bit can also be restored
when it is the only defect. The decoder then repeats every product-code
check and requires the original masked Reed–Solomon validation. Each JSON
event includes `corrected` in this mode. SYNC, slot type and CACH checks
stay exact. A valid codeword does not authenticate a caller.

An idle neighbor can establish timing. A voice-only neighbor cannot, so busy
repeaters can yield missed calls. The decoder never carries an ID over a gap.

Synthetic tests cover both polarities, two slots, shaped noisy samples,
missing symbols, corruption and an isolated end of call. Verification against
independently labelled off-air recordings remains open. The offline decoder has no
live radio control, audio decoder or transmit path.

The implementation follows [ETSI TS 102 361-1 V2.7.1](https://www.etsi.org/deliver/etsi_ts/102300_102399/10236101/02.07.01_60/ts_10236101v020701p.pdf)
for burst layout, slot numbering and parity, and
[ETSI TS 102 361-2 V2.5.1](https://www.etsi.org/deliver/etsi_ts/102300_102399/10236102/02.05.01_60/ts_10236102v020501p.pdf)
for group voice fields and service options. Test vectors use synthetic IDs
and published coding tables. See the module comments for table numbers.
