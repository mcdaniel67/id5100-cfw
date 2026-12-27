# APRS home dial and temporary tuning

The dial of the active APRS side selects a
channel on dual-watch Home. APRS reads the raw knob movement after stock
counter consumption and before the stock frequency or memory change.
The other knob, menu navigation and power-on recovery follow stock.

## After power-off

APRS mode comes back by itself: two seconds after it settles, `keep_tick` in
`aprs_target.c` stores the side, the channel and what the side was on before (Hz,
offset, duplex and tone flags) in the private settings record (bytes 78 to 90).
Byte 79 holds channel bits 3–4, so all 32 bank entries come back; it is 0 in older records, which read as
before. An older build ignores it and would take entry 9 for entry 1. A save that fails is tried once, then
again only after another save has worked. A save stops the receiver for a moment, happens only on a
change, and waits while AUTO is armed. After a restart, once Home is up on dual watch
and that side is idle analog FM, the same entry as the APRS key is used; it gives up
30 s after boot. AUTO is never stored, so it is always off after a restart. If stock
kept the APRS frequency as the VFO's own, leaving APRS still returns to the stored
one. Turning APRS off, or taking the side for something else, is remembered too.
Holding QUICK at power-on skips all of it. Checked on a radio on side A: on, off and a channel
change are each stored, and after a power cycle APRS came back disarmed on the same channel
within 16 s. It also came back on side B, on 440.800. The return to a different earlier frequency has host tests only.

## Dial hook

At `FFF39DD6` and `FFF39DDB`, E8 calls `FFF3B603` with band 0 and 1.
That function reads `12049 + band` and the last consumed value at
`12005 + band`. It saves the new consumed count, updates the stock
idle indicators and computes the accelerated delta. At `FFF3B6E5`
it loads the step count into R1 and calls `FFF3D2F0`. The band is R4,
the earlier count is R9, and R2–R3 carry the other stock arguments.

The integrated build replaces the final five bytes at `FFF3B6E5`
with BSR.A and a NOP. The hook checks platform magic, valid band,
APRS dial owner, Home, screen depth, modal state and dual watch.
The fallback restores the displaced R1 load and jumps to `FFF3D2F0`.
The APRS path subtracts R9 from the consumed counter with byte wrap
and accumulates the signed result in the owner's mailbox. UI tick
drains the mailbox. The other side retains its stock acceleration and
memory or VFO actions.

**Turning a dial from software.** Adding to the counter at `12049 + band` acts as
the physical dial: stock consumes it (`12005 + band` follows), applies its own
guards and saves as usual. Live, disarmed, over the debug port: A in VFO mode
stepped 144.390 to 144.400 and back in 5 kHz clicks; B in memory mode walked
three memories out and back (`12337 + 2 * band` is the memory number). Send
memory clicks one at a time: a change of -2 moved one memory. The running APRS
side takes its dial as described above. Whether a real click in between is lost
is untested.

**Entry from software.** `target/radio_set.c` calls the routines behind the
keypad's own finishers, from the foreground loop:

| Step | Stock routine |
|---|---|
| Frequency | range `FFF60E0C(hz)` = 0, band `FFF27EA5(hz)`, step class `FFF29BF2(hz, band)`, then `FFF3D6CE(hz, class, side)`, `FFF60F17(side, 1)`, `FFF27A46(side)`, `FFF1415F()` |
| Memory | `FFF272B5(n, side)`, `FFF3C992(side)`, `FFF0A5A1(side)`, `FFF0A63E(side)` |
| Bank mode | first `FFF2732C(bank, side)` and `FFF27308(channel, bank, side)`, or stock reopens the bank on its old channel |
| VFO or memory mode | `FFF3C690(0 or 1, side)`; `FFF26E87(side)` reads it (1 VFO, 2 memory) |

Settings, called the same way:

| Setting | Stock routine or record | RAM |
|---|---|---|
| TX power | `FFF2802A(0 low, 1 mid, 2 high; side)`; reader `FFF28008(side)` | `1396B` VHF, `1396C` UHF |
| Duplex | record byte 12 bits 2-3 (1 minus, 2 plus), then `FFF27A46(side)`; offset Hz at record 4 | `122A1 + 57*side` |
| Tone | record byte 14 low nibble (0 off, 1 TONE, 3 TSQL, 5 DTCS), `FFF27A46`, `FFF46FAB(side)` | same record |
| Skip | `FFF27492(0, 1 skip or 2 PSKIP; memory)`; stock writes EEPROM | `103E2` skip, `1045F` PSKIP bitmaps |
| Scan | `FFF502F2(side)` start with the kind last chosen, `FFF4F1B2(side)` stop; `FFF50328(side)` opens the scan list (`0A92` bit 4) | `1397D + side` bit 7 while scanning |
| Monitor | `FFF39F24(0, side)` on, `FFF3A0C7(side)` off | `1397F + side` bit 6 |
| Menu setting | descriptor `FFFA5968 + 40*id`: +0 byte, +12/+16 lowest and highest, +24 its writer (`FFF2D42D`: byte + MAIN side), +28 its follow-up. Commit is `FFF2CBC4` then `FFF2C5CD`: write, follow-up, `FFF1415F()`. Background task `FFF1BB26` compares `12685`–`13D73` with its copy at `E68C` 32 bytes at a time and writes changes to EEPROM `28880` | the byte |
| Pop-up, entry screen open | read only | `0B44`, `13ED6` nonzero |

Power, duplex, tone, skip, scan and monitor were run from RAM on a radio and
read back; the settings returned to their old values.

Following direct calls from these routines and from the allowed soft-key
handlers (action table `FFFA9880`, label rows `FFFBE862`) reaches no path to
the PTT request `FFF44506`. Indirect calls were not followed.

| Setting | Stock routine | RAM |
|---|---|---|
| Volume, squelch | one step: `FFF3DFF0`, `FFF3E936` `(0 down or 1 up, side)`; raw level per step: `FFF25A7A(step)`, table `FFFC9C91`, 33 entries | `13D79 + side`, `13D7B + side` |
| Mode | allowed when `FFF3C91C(mode, hz)` = 0, then `FFF3C85D(mode, side)`: 0 FM, 1 FM-N, 3 AM, 4 AM-N | reader `FFF2723A(side)` |
| Step | allowed when `FFF28F8B(index, hz)` = 0; then as the stock pop-up (`FFF486C6`): record byte 10, `FFF60F17(side, 0)`, VFO save | reader `FFF28ED0(side, 0)`; sizes in Hz at `FFFACB54`, 14 = Auto (air band) |
| TONE, TSQL, DTCS value | index in stock's lists, then `FFF27A46(side)`, `FFF46FAB(side)` | record byte 13 bits 2-7; byte 13 bits 0-1 with byte 14 high nibble; byte 15 |

To reach a level, write the neighbouring raw level and take one stock step. DV
is not offered: with GPS Auto TX set it can transmit by itself. Levels, FM/FM-N
and tone values were run from RAM on a radio; AM was refused outside the air
band and is untested inside it.

`10364` holds one bit per memory, set when empty. the low five bits of `104DC + 2n` are the bank and
`104DD + 2n` the channel in it.

## Tuner

The active stock record starts at `122A1 + 39h × band` and accepts
the same unaligned longword store used by stock. The UI takes a
snapshot of its receive frequency, offset, operating mode, memory
and bank selection, and the flags affected during temporary tuning.
Tuning changes the frequency and zeroes the offset, duplex and
tone selections within that record. The masks come from the E8
instruction listing. `FFF270B0` reads +8 bits 0–3, `FFF451B9`
reads +12 bits 2–3 for the TX split, and `FFF26F7D` reads +14
bits 0–3 for tone selection. All other bits remain in place.

The call to `FFF43071(band)` queues stock tuning. Confirmation
reads the working frequency, receiver feedback at `670 + 20h × band`,
the two per-band copies at `B20 + 4 × band` and `B2C + 4 × band`,
and the stock tune flags. Exit restores the captured fields and
queues the same stock path. The mode and memory indices are used
as identity checks. The service does not call a stock save routine
or change a memory record. The UI discards the snapshot if stock
replaces the working record.

The 1.73 read-only trace showed both sides' idle FM working and
feedback words in agreement, including A and B in memory mode.
The new hook executes in a host instruction model using its actual
assembled opcodes. Cases cover both owners, wrap, saturation and
stock fallback. Bench acceptance still needs the two physical dials,
actual receive frequency and codeplug restoration on both sides.

## Runtime state

The 40-byte session at `1C3C8..1C3EF` follows UIV1. It survives page
navigation and resets on boot. `tools/combined.py status` reads its
eight-byte prefix on MAIN 1.80 and later.

| Offset | Meaning |
|---|---|
| 0 | Layout revision 1 |
| 1, 2 | Active flag and side (0 A, 1 B) |
| 3 | Requested channel index, zero-based |
| 4, 5 | Awaiting tune feedback and restoration phase |
| 6 | Confirmed owner (0 A, 1 B, 2 none) |
| 7 | Confirmed profile flags, bit 0 for 9600 and bit 1 for TX capability |

The channel starts at index zero and survives exit in RAM. A matching
stock memory cannot enter APRS or select a profile. During dial changes
the UI withdraws the owner, the service cancels queued requests and the
sampler stops. The dial accumulates further movement during this wait.
Only a confirmed working record enables the service again. The stock TX
selector must still agree with the owner. An armed beacon waits if the
other side holds the selector. No selector override is written.

## Optional channel bank

Omit `--aprs-bank` on the integrated MAIN builder for
the built-in channels. To supply custom channels,
add `--aprs-bank /private/path/channels.csv` to that build. This reads a
normalized UTF-8 CSV at build time. It never reads or writes the live
codeplug. An export with different columns needs conversion first.

```csv
Bank Name,Bank Channel,Name,Frequency,Mode,Duplex
APRS,1,1200 N AMERICA,144.390,FM,
APRS,2,9600 ALT VHF,144.350,FM,
APRS,3,9600 ALT UHF,440.800,FM,
```

The importer sorts the APRS bank by optional bank channel. Unnumbered
entries follow in file order. Names start with the baud rate and a space
followed by up to 16 printable ASCII characters. Use unique simplex FM
frequencies in 144–148 or 420–450 MHz. The limit is 32 entries. An absent
APRS bank leaves the defaults in place. **Every imported row is receive
only**, even a copy of the 144.390 profile. Only the built-in 1200 profile
can request a beacon.

## Display replay

Pass a private 1,092-byte dual-watch Home capture from MAIN RAM at
`0xC94` as `--home-base` to `tools/headsim/adl_drill.py`. The drill
substitutes only the 256-byte draw list at +340 hex for home fixtures.
The key labels, stock memory fields, time, focus and any stock overlay
come from the capture. The APRS side and its AUTO state come from the
fixture. To replay the exact captured screen, supply the same file as a
`home-*.blk` fixture. Validate the original ADL CRC before treating a
multi-request serial read as coherent.

The head publisher at `08031A86` handles a change to byte 4 separately
from a new display marker at +440 hex. The simulator seeds the previous
visible byte 4 and the preceding marker so the captured frame takes the
normal full-copy path. Every byte of the submitted block still passes
through the stock serial parser. Unicorn 2.1.4 failed with an invalid
instruction at `0807D0B0` on the QUICK overlay even with the stock head.
The same code and capture passed under Unicorn 2.1.3 in an isolated
environment. No change to the head image was required.
