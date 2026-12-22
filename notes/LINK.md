# MAIN to XIAO link

The XIAO ESP32-C5 on the MAIN debug pads ([wiring](HARDWARE.md#xiao-esp32-c5-wired-test))
receives a framed stream on SCI4. Version 0 runs from the `link0` RAM module and
is outbound only. The link1 RAM build adds a narrow return channel.
The proposed resident transport is separate. See [ROADMAP](ROADMAP.md) E.6.

## Framing (v0)

SCI4 TxD4 (CP322) to XIAO D7, 9600 8N1. Frames are SLIP-delimited
(`C0` end, `DB DC`/`DB DD` escapes). Each body is followed by a CRC-16/X-25
over the body, low byte first. Code: `hardware/xiao-kiss/main/frames.h`.

The body type comes from its first byte. Below `0x10` it is typed. Anything
else is a bare AX.25 frame from the original kissrx module. An AX.25 address
byte is a shifted ASCII character, so it is at least `0x60`. A receiver
therefore accepts both streams.

| Type | Name | Payload |
|---|---|---|
| `01` | AX25 | AX.25 frame without FCS, 16–328 bytes |
| `02` | RUN | `gen`, offset u16 big-endian, 1–48 bytes of the display block |
| `03` | COMMIT | `gen`. Runs since the previous commit form one update |
| `04` | STATS | version, flags, then u32 big-endian `ax_lost ax_sent runs commits refreshes wire_lost` |

## Display mirror

The mirror covers the 0x444-byte block at MAIN RAM `0xC94`, which MAIN sends to
the head ([MAIN-LINK](MAIN-LINK.md)). link0 compares it against a shadow at
`0x1E000–0x1E443` and scans up to 128 bytes per tick. It sends each changed
run, merging gaps shorter than 4 bytes. A sweep that sent runs ends with a
COMMIT. On an idle sweep it sends one 48-byte refresh chunk about every
100 ms, followed by a COMMIT. A XIAO that reboots or drops bytes therefore
converges within roughly 2.5 s without any request. The tick runs in the
foreground like the head sender, so a run never contains a half-written record.

`link_rx.h` applies runs and snapshots the block on each COMMIT. It marks the
mirror complete once every byte has been written since boot. Byte `+0x440` is
MAIN's publish marker and changes on every send. The XIAO ignores it when
deciding whether the screen changed.

Rendering stays off the XIAO. `tools/headsim/live.py` polls
`/api/head?since=SEQ`, publishes the block through the real head image under
Unicorn (about 40 ms), and posts the 5,120-byte framebuffer to `/api/head/fb`.
The web page draws that buffer. The renderer needs the private head image
matching the installed head (pass `--head`; the default is a packed 1.27
image).

`tools/headsim/record.py` reads that same endpoint at 25 Hz and writes a GIF
with the recorded timing (`--clip aprs-side|aprs-menu|aprs-about|modchip`),
drives the radio with taps/keys through the XIAO and head event presses over
RTS05 (`--press`), and captures the web page itself over Chrome's
`--remote-debugging-pipe` (`--page`, optionally `--page-clip`). Taps resolve
through the head image's touch decoder, so the renderer must be running.
`--page-demo bridge` clicks the recorded page (heard-list map zoom, Raw and
Heard tabs); `--page-clip bridge-head` drives the radio through the same
recording without a web tap.

**Coverage.** `live.py` renders through `LiveDrill`, a `HomeDrill` without
the display-read `UC_HOOK_MEM_READ`: under Unicorn 2.1.4 that hook dropped
Thumb IT state and faulted the stock class `06` MENU painter at `0x08042DD0`.
Without it the mirror paints dual-watch home (class `03`/`04`), the APRS
panels, stock MENU class `06`, INFORMATION class `05`, Modchip and
Version/About class `1D`. A block snapshot whose screen class and draw-list
record disagree (a link sweep spanning a block update) is held instead of
rendered, and a block the head publishes only partially is retried through a
fresh emulator, so a transition never flashes the stock fallback or a torn
frame. All demo GIFs under `notes/assets/` are rendered
this way; no camera captures remain. `--clip modchip` expects the Modchip
page on screen; the other clips start from the APRS-side Home screen.

## Priorities and budget

Each tick sends one byte at most (about 1,130 passes/s against 960 bytes/s at
9600). Frame choice: pending AX.25 first, then STATS every 2 s, then display
runs or a commit, then refresh. A busy display delays APRS frames by at most
one frame, about 60 ms. SCI4 stays enabled while link0 runs, and it never
takes an SCI4 another owner has enabled.

## Operating link0

`tools/link0.py status|load|unload` runs over RTS05. It runs idle checks,
writes in 32-byte blocks with readback and per-block retry after a lost
reply, and enables the tick last. Unload clears the module pointer first.
If SCI4 was left mid-burst, unload stops it. MSTPCRB is little-endian in byte
reads, so the SCI4 module-stop bit is bit 3 of `0x80017`.

A stopped clock can hide retained TE/RE bits. On the bench SCR read 00
while stopped and 30 with the clock restored. Releasing the pin mux alone
did not recover the link. Check ownership before diagnosing a silent UART.
The cause of the retained state remains open.

Removing both supplies dropped link0. Radio DC removal alone left RAM
intact in one test. The current path is unverified ([RX_FAULT latch](APRS-RX.md#known-bug-a-leftover-sampler-latches-rx_fault)).

## Live result, 2026-12-13

On MAIN 1.82-E00 with head 1.27-000, link0 replaced kissrx in place. The XIAO
counted 201 commits with 0 bad frames, a complete mirror, and APRS frames
forwarded with 0 lost. The rendered framebuffer matched the radio's Home
screen: the APRS side with Last Heard and the radar, the SUB repeater memory,
the clock and the soft keys. Host tests: `hardware/xiao-kiss/test_link.c`
covers cold convergence, sparse edits, END and ESC in data, a rebooted
receiver, AX.25 priority, stats, the untyped stream and SCI4 contention.

## link1 RAM build · duplex status

This opt-in build shares the v0 sender. It adds a single typed exchange
on the existing 9600 8N1 wires. It uses neither DTC nor new permanent RAM.
The first byte is type 09, followed by a kind and a big-endian u32 poll
sequence. Only kind 2 includes one more byte.

| Kind | Direction | Meaning |
|---|---|---|
| 1 | MAIN → XIAO | Poll with current service pass number |
| 2 | XIAO → MAIN | Same sequence plus BLE subscribed flag (0 or 1) |
| 3 | MAIN → XIAO | Receipt confirming the one accepted reply |

In mirror mode MAIN polls every 2,260 passes when AX.25 allows it. Replies
must pass the SLIP, CRC, length, kind, subscription range and sequence
checks within 1,000 passes. Duplicate replies cannot trigger another
receipt. No debug parser, memory write, key, tune or RF request can be
selected by the peer. CRC and sequence protect integrity and freshness,
not authentication.

The XIAO replies at most twice per second. The app uses open-drain D6
for a paced response, then disables output. CP326 supplies the idle bias.
The pin's behavior during boot and off-state leakage need independent
electrical qualification. The foreground receiver is deliberately slow.
UART errors reset the partial frame and the next poll resynchronizes.

`/api/status` reports `return_path.polls` (sampled at STATS),
`receipts` and `age_ms`. Receipts may lead the sampled polls by one.
A zero receipt count means there is no round-trip evidence. A receipt
confirms serial traffic only. The phone can be disconnected.

From the root, build and test in an isolated directory:

```sh
out="$PWD/work/duplex"
mkdir -p "$out"
cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -DLINK_DUPLEX \
  hardware/xiao-kiss/test_link.c -o "$out/test" && "$out/test"
```

Only link4 is a module build target now; the XIAO host tests still compile
each older generation (`LINK_DUPLEX`, `LINK_MSG`, `LINK_INPUT`) from
`link0.c` to check peer compatibility.

The revised 2,952-byte build starts in **quiet** mode. Commands replace
`status` above. Each uses RTS05 briefly and requires the same local image.

| Command | Effect |
|---|---|
| `quiet` | New AX.25 packets only. No background display, stats or polls. |
| `probe` | One poll, then return to quiet. Check the accepted and receipt counters. |
| `mirror` | Display, periodic stats and ongoing return-path checks plus AX.25. |
| `status` | Read counters. This itself creates USB serial traffic. |

In quiet mode the web radio indicator ages to waiting and the display
can show an old snapshot. A disabled SCI4 between packets is expected.
Use `load` or `unload` in place of `status` with the same image and
matching ELF. The loader verifies the installed tick before clearing P05
input enable. Use one owner of RTS05. MAIN 1.83 clears the RAM module
pointer on integrated reset, so load again after a restart.

**Build evidence, 2026-12-14.** Base eb9599e with local duplex changes.
RX GCC 15.2.0 produced the initial 2,924-byte module in work/duplex/rx. Hook
1D195 and all allocated bytes matched the ELF. Both v0 and duplex host
tests passed with address and undefined-behavior sanitizers. Tests include
corruption, replay, recovery from UART error and clock removal. ESP-IDF
6.1.1 built link1-01 with the previous SDK configuration and partition
table. The device accepted the app over Wi-Fi, moved ota_0 → ota_1 and
confirmed valid. SHA-256 values relative to private work/duplex:

```text
ecea1a0da741774917037d8ac985efd59a1ac1d7aeedaf7aaa22e82209b6ad60  rx/link1.bin
e6accd694d658f7e9402fbc7e8484aca6b4b7b710e87361d217ca969fdc931dd  quiet/link1.bin
079a33fbbe9ca726a5e8e3019424800d361e1793d30e595be57546b40ba67d34  build/xiao_kiss.bin
3d02c34311d4a21a0d5a72ae362051d5c95cfd75bcfa459adc90e5c3a7a43fed  sdkconfig
```

**Live 1.83 results, 2026-12-14.** The initial link1 build produced two
XIAO receipts. The quiet-capable revision started with SCI4 stopped.
One probe earned one receipt. A subsequent 30-second mirror run brought
the revised module to 16 accepted replies, 0 UART errors, 0 invalid replies,
595 display commits and 0 wire losses. The XIAO reported 18 receipts total,
a complete mirror and 0 bad bodies. After quiet was selected the next
sample showed SCR 00, SCI4 stopped and unchanged counters. No phone
subscribed in this run. The receiver was off, so APRS forwarding in the
revised quiet build has host coverage only.

The owner reported longstanding electrical noise during the RTS05 upload
before link1 activation and silence after the previous module was removed.
This implicates activity outside the D6 reply alone. The coupling path,
audibility during mirror-only operation and behavior with phone connected
remain unresolved. Avoid continuous debug polling during listening tests.

## Phone messaging

APRSdroid addressed messages and acks reach RF through MAIN's existing
runner. Every layer is opt-in and each layer re-checks the request. Code:
`hardware/xiao-kiss/main/phone_msg.h`, `link0.c` built with `-DLINK_MSG`
(`link2.bin`), `target/link_msg.h`, `target/aprs_message.c`, and
`beacon_run.c` built with `-DLINK_MSG`.

**Opt-ins.** Off at each of these layers means nothing is offered or sent.

| Layer | Off by default | On |
|---|---|---|
| XIAO build | `PHONE_MSG_TX` 0: phone writes are counted and discarded | Offers parsed messages on MAIN polls |
| MAIN build | Without `-DLINK_MSG`, standalone CFW has no mailbox reader and no message frames | The runner consumes the mailbox |
| Radio, local | Never authorized at boot or after DISARM, a fault or 30 minutes | `tools/link0.py msg-auth` queues runner command `M` over RTS05 |

The phone, the XIAO and the module cannot authorize. Quiet link2 polls only
while the resident reports authorization. Without it, SCI4 carries APRS
only.

**Path.** The phone writes KISS. The XIAO accepts a port 0 data frame with
an AX.25 UI header and `:ADDRESSEE:text{id` or `:ADDRESSEE:ackid`. It drops
positions, status, telemetry, `rej`, `{MM}AA` reply acks, non-printable
text, `| ~ {`, more than 67 characters, other KISS commands and partial
frames. A BLE session change resets the parser. The outbox holds four
entries for at most 120 s and drops duplicate pending entries. It answers a
poll with one OFFER, structured fields only and never a frame, paced at
about 3.5 ms per byte. With no RESULT it offers the same `req_id` again
after 3 s. After BUSY or RATE it backs off 5 s. One request is in flight at
a time.

The module accepts an OFFER only within 3,000 passes of its own poll and
with the poll sequence echoed, an exact length and a CRC. It writes the
mailbox (`0x1E700`, `struct link_msg_box`) only if the mailbox holds no
offered or accepted request. Otherwise it answers BUSY itself. It reports
each resident verdict as a RESULT.

**Resident checks.** The resident runs these checks every step. It reads
the mailbox only while `MOD_PTR` is `0x1D000` with an `RMOD`/`RMU1`
header, so never while `update-entry` owns the window.

1. Local authorization is current.
2. The mailbox CRC matches.
3. Fields validate. The source is this station's base call with any SSID,
   so ACKs reach the phone's call. The addressee is 1–9 characters of
   `A-Z 0-9 -`, not `BLN*`/`NWS*` and not ourselves. The msgid is 0–5
   alphanumerics. Text is 1–67 characters of printable ASCII without `| ~ {`.
   An ack has an id and no text.
4. The runner is idle with no pending, manual or message work, and it has
   a valid APRS TX owner and settings.
5. At least 5 s have passed since our last transmission.
6. The same request was not accepted in the last 25 s. APRS retries
   arrive after at least 30 s and pass.
7. The token bucket allows it: a burst of 3, refilled one per 20 s.

Accepted requests set `BEACON_MESSAGE` on the single pending opportunity.
They pass every existing gate except GPS: band, frequency, voice, carrier on
both bands, clear qualification, coordinator RX stop, re-check at ROUTE,
the 1.8 s burst bound and release. The frame uses the station's tocall and
path with the validated source. It is staged with `manual_policy` 2, which
only `aprs_dynamic_begin_fresh` (the runner) accepts. The RAM-module API
refuses it.

**Outcomes.** Results are SENT or FAILED (cancelled, interrupted or
faulted). There is no retry inside the radio: the phone's APRS retry
decides, and a failed request is forgotten for duplicate purposes. A queued
message is cancelled by DISARM, unload, a mailbox overwrite (the replacing
offer is refused too), an owner or band change, or a fault. A fault also
revokes authorization. `M` is refused without a TX owner. The coordinator
`tx_due`, the UI quiescent check and `update-entry` treat a pending message
like a manual beacon.

**Range.** Resident state is 48 bytes at `0x1C4C0`, between slot metadata
and packed symbols (asserted in `layout.h`). The mailbox at `0x1E700` is
checked against the display shadow, the `update-entry` budget
`0x1E400–0x1E5FF` (enforced by its build) and the window end.
`tools/link0.py unload` invalidates the mailbox before clearing the module
pointer.

**Delivery status.** APRSdroid's `BLE OK` means the XIAO took the bytes.
The XIAO web status (`phone_msg`) and serial log show offered, accepted,
sent, failed, rejected and reasons. Only a returning ACK proves delivery.

**Tests (host only; no device, RF or flash):**
- `target/test_aprs_message.c`: validation and identity, frames decoded
  back from NRZI, duplicate vs retry, rate, and the unchanged position
  frame.
- `target/service/test_msgtx.c`: the runner and coordinator with mocked RF
  and the real TGI3A ISR. Covers off by default, authorization and
  expiry, carrier wait without GPS, module-API refusal, cancel, unload,
  utility ownership, PTT, fault, minimum gap and no auto-beacons.
- `hardware/xiao-kiss/test_msg.c` (`-DLINK_DUPLEX -DLINK_MSG`): phone KISS
  through the outbox and link2 into the mailbox, checked by the resident's
  CRC and validation, with RESULT back. Covers corruption, stale window,
  BUSY backoff, expiry and the quiet stop.
- `tests/test_link_loader.py`: mailbox invalidation order.

**Builds:**
- link2 was a 3,624-byte module ending at `1DE28` (no longer a build target).
- `firmware.mk EXTRA_CPPFLAGS=-DLINK_MSG` builds the resident at 57,456
  bytes against 54,780 without it. RX `.bss` is unchanged.
- ESP-IDF builds the XIAO firmware with `PHONE_MSG_TX` 0 and 1.

**Remaining live checks:**
- Offer pacing against the real foreground loop rate (UART errors and
  `offer_invalid`).
- An authorized message on the dummy load, decoded by Dire Wolf.
- An ACK round trip with a second station.
- DISARM and PTT cancellation on the radio.
- `update-entry` after `unload` with the mailbox live.

## Boot-loaded link

**`--link-autoload` embeds link4** (it embedded link2 before `4f44deb`). The image
may run to `0x1E448` (link4's transmit buffer); the loader clears the rest
of the window, copies and verifies, sets PROBE and publishes the pointer.
`embed_link.py` and `audit_integrated.py` refuse an image whose
`_remote_grant`, `_rin` or `_link_mode` bytes are nonzero, so remote input
starts off until `tools/link0.py remote-auth`; the audit also checks the
TXI4 DTC vector. The text below describes the original link2 autoload; the
loader contract is unchanged.

The optional `--link-msg --link-autoload` profile packages the matching
link2 binary as flash data. The service copies it into the existing module
window after the stock QUICK check, before the platform gate opens. The
binary contains the module header, correctly ordered RX code and zeroed
data. The generator checks the header, tick, quiet mode and image extent.
The loader clears the rest of the window including any stale request,
verifies the copy and sets the one-shot PROBE selector before publishing
the pointer. There is no remote-input grant or phone authorization.

Turning the radio off at the panel can leave P05's input enable (`8C060` bit 5)
and SCI4's SCR set while SCI4's clock is stopped (live). The module used to read
that as another owner and never opened the port: Link "Quiet", `wire_lost`
climbing, nothing on the wire. Before its first use, and after a restart under
it, it now clears those leftovers if the clock is stopped and P04/P05 are not
driven. A running clock or driven pin is still left alone. Host-tested.

A missed HELLO leaves the module quiet. It still forwards received APRS
frames, so a late XIAO can receive them. A reply confirms a peer and its
phone status only. It does not identify supported features. A radio without
the wiring should use the standalone profile to leave SCI4 untouched.

The module owns the normal RAM slot until unload. No tick reinstalls it.
Keep its matching `autoload/link2.{bin,elf}` for inspection and unload
before using another module or the update-entry utility. A reset restores
link2. Do not assume remote update entry for a new trigger.

Local build receipt for the prototype on 5610332af9911107c90070b8da3058b17f176652
plus working changes, RX GCC 15.2.0, storage, head title/panel, native dial,
1.84 memory names and regional records, LINK_MSG and LINK_AUTOLOAD:
`work/plan185/final/fullauto/integrated.bin` is 84,848 bytes, SHA-256
`6b5d828729356da19325f126bc1b450e87d2260ecfa59d3a5ec0a3159493c189`.
The same profile without autoload uses 81,128 bytes. RX state still ends
at 0x1F7C8. The standalone build without private lists is unchanged at
54,780 bytes.

The isolated 1.85-E00 candidate under `work/plan185/candidate/work/patcher`
has SHA-256 `0d6a15bc78712d7cdfdfd81df93e0a93f62fe31f4fb4239c971b4cbe2be216aa`.
The independent unpack audit matched the protected tail, other CPU images,
six hooks, UI revision 4 and the embedded 1.84 link2 binary
(`d5d1f9d8f22ca0f578727698c1a21f159550fd24587adb600e8f20b03aee973e`).
Offline install selection chose MAIN alone against the recorded identity
with MAIN 1.84-E00. Remote check-entry from 1.84 passed with the message-aware utility.
Cold boot, warm restart,
SCI4 recovery, simultaneous power-up, no-peer behavior and unload followed
by QUICK entry still need hardware checks.

## Remote head input (link3, RAM)

link3 is link0 built with `-DLINK_DUPLEX -DLINK_MSG -DLINK_INPUT`. It writes
the head's inbound event pair at `12046/12047` the way the head does, then
clears it after the requested hold, only if the bytes are still its own. It
never writes while the pair is non-zero, never re-applies an id, and is off
until `tools/link0.py remote-auth` grants 30 minutes over the debug cable.

The pair is `[class of the screen shown, code]`, not a key class. Live
captures: MENU `01`, HOME `02`, DR `03` on Home (`03`) and on MENU (`06`);
QUICK is `04` (seen as `1D 04`). Touch codes come from the head firmware's own
decoder for the current screen (`tools/headsim/live.py`). The XIAO takes the
class for hard keys from byte `0x55` of the mirrored block. link3 accepts
classes below `0x20`; on screen `1D` only `01` and `04`. Unverified: HOME on
screens other than Home, QUICK outside `1D`, long press (class `16`), dials.

When the grant ends, inputs are refused and, in quiet mode, MAIN also stops
streaming the screen (it streams only for MIRROR or an active grant); polls
drop back to the routine rate. The web page then shows the last screen with
no indication; renew with `remote-auth`.

**Tap to paint** (`tools/tap_latency.py`: presses MENU through `/api/key`
and again to close, so nothing is selected; times key to `applied`, to the
screen class changing in the mirrored block, and to the first renderer
framebuffer after that). link4 rx5 at 153,600, n=10, medians:

| Setup | Key → screen on XIAO | Key → paint |
|---|---|---|
| Wi-Fi modem sleep, renderer 60 ms | 173 ms | 334 ms |
| Power save off (`ps` 0) | 205 ms | 354 ms |
| + renderer interval 20 ms (default now) | ~210 ms | 309 ms |

The page polls the framebuffer every 150 ms on top. Power save off cut each
XIAO HTTP request from ~83 to ~26 ms but not tap latency; the renderer
itself paints a frame in ~18 ms. Removing the renderer's sleep entirely
made things worse (it starved the XIAO's single HTTP server). What remains
is mostly key to screen: MAIN's 100 ms input poll (`REMOTE_POLL`), the
XIAO's 2.5 ms per-byte reply gap (~40 ms for an offer), the stock UI's own
redraw and the ~72 ms to send a whole 1,104-byte block at 153,600.

## link4 (RAM) · DTC transmit at 153,600

link4 is link3 plus `-DLINK_FAST`: MAIN sends through the DTC instead of one
byte per pass. RAM only; load it over the debug cable like link3. Host test
`hardware/xiao-kiss/test_fast.c` (in `make host-check`).

**Transport.** TXI4 (vector 232) activates the DTC, normal mode, byte, source
incrementing from the transmit buffer into TDR4. The record is `volatile`
(the DTC writes SAR/CRA back); the kick stores it with CRA last and reads it
back, then routes TXI4 by the ICU rule (IEN0 off, IR 0, ISELR232 = DTC).
With interrupts masked it then sets TIE, reads SCR back, clears IR again,
sets IEN0 and writes the first byte last (rx5). TXI fires only on TDRE's
rising edge with TIE already set: writing TDR before TIE lost that edge
live, about once in 20-40 frames, even with interrupts masked (rx4). Setting
TIE while TDRE is already 1 raised no TXI in any snapshot; the second IR
clear discards one if it ever does. rx5 ran 1,579 frames live without a
stall; the earlier builds stalled within 21 and 38. Each frame ends with TIE, IEN0,
ISELR and IR cleared in that order. With DISEL 0 and IPR 0 the completion
request never reaches the CPU.

**Stalls are abandoned, never repaired.** If TEND shows an idle transmitter
for 4 passes while CRA is non-zero, or a frame exceeds 256 passes, the tick
records `stall` (pass, frame length, SAR, CRA, kick count, SSR, SCR, IER1D,
ISELR232, IR232, DTCST), quiesces TXI4 and the DTC and falls back to 9600.
It never edits a descriptor the DTC may still own. XIAO → MAIN
stays foreground-polled: SCI4 has one BRR, so it also runs at 153,600, and
the XIAO keeps its 2.5 ms byte gap.

**Step-up and recovery.** Everything starts at 9600. After an answered poll,
MAIN sends `0C 01 seq BRR 9` in place of a poll; the XIAO answers `0C 02 seq 9`
at 9600 and switches once it has left; MAIN switches when its current frame
has. MAIN returns to 9600 after ~6 s without an accepted reply, then waits
~60 s before offering again; an unanswered offer counts as a failure. The
XIAO returns to 9600 after 1.5 s without a valid frame. A reset or reboot on
either side therefore converges on 9600. MAIN never offers while the DTC
runs for anyone else. Each switch resends the whole screen.

**Remote grant (rx6).** Stats `flags` bit1 is set while remote control is
granted; when the grant ends (expiry or `remote-revoke`) MAIN sends one more
stats frame with it clear, then quiet mode stops. The XIAO reports
`remote.granted` and the page says "remote control expired" only after it
saw a grant, so older modules (never bit1) show nothing. Remote polls run
every 57 passes (~50 ms) at 153,600 and never while a reply is arriving;
25 ms would replace the challenge before the XIAO's ~31 ms modelled
turnaround (`test_fast.c`). `remote-auth --minutes N` (1..240) sets the
length in passes (~1130/s), so it is approximate.

**Display.** No shadow: a 32-bit Fletcher-style sum per 48-byte chunk (23
chunks, 92 bytes). A changed chunk goes out whole; the background refresh
repairs a sum collision.

## Burst app sessions (launcher profile)

Plain link4 is unchanged. On the bench all 16 launches took 0.43 s from
injected QUICK to the last fragment (3.6–5.3 s at 9600), and 712 replies
arrived without a receive error, stall or fallback. LCD timing with physical
keys and APRS reception during a session are still open.

**Reception.** While fast, RXI4 (vector 231, `1D39C`) activates the DTC in
repeat mode: byte, RDR4 to a 240-byte ring at `1E300–1E3EF`, DISEL 0. Repeat
mode reloads DAR itself and its counter never reaches zero, so no request
reaches the CPU. The foreground tick drains the ring up to the DAR the DTC
wrote back. The ring holds 15.6 ms at 153,600; the longest main-loop gap
recorded is 10 ms. A lapped ring fails the frame CRC. A receive error raises
no RXI, so the tick still clears ORER/FER/PER as before. Every fast session in
this profile uses the ring, including remote control and the mirror.

**Negotiation.** Unless the link is already fast, on launch MAIN offers BRR value `89` (`LINK_CAPS_BURST`: 9
plus bit 7) before the first app poll, up to three times 200 passes apart.
A XIAO without burst support refuses that value and stays silent, and the
session continues at 9600. Offering plain `09` would switch an older XIAO to
a speed at which it ignores app polls. After the switch MAIN waits 12 passes
for the XIAO to change rate. The XIAO sends app replies unpaced only after
accepting `89`. This profile's ordinary step-up also offers `89` first and
falls back to `09` at the next poll if that goes unanswered. An open Modchip
page therefore leaves a link that a launch reuses at once. A link stepped up
with `09` excludes apps.

**Modchip page.** The module publishes `apps` (busy `A0`, ready `A1`, running
`A2`) in the companion block and consumes `launch`. Only the page's Apps row
sets it, and a request from before the module's first pass is dropped. While
`apps` is running the page ignores every key but BACK and MENU, stops its
`watch` polls and leaves the draw list alone, so app keys never switch remote
control or messaging underneath.

**End.** The rate stays up for SCI4's 1 s idle-off, so a quick relaunch
reuses it. Then MAIN releases RXI4, TXI4 and the DTC, and the XIAO returns to
9600 after 1.5 s of silence. A lost reply still ends the session. Input is
never repeated. If the accept itself is lost, the session times out and the
next launch works.

`tools/link0.py unload` also clears the RXI4 routing.

## Modchip menu (link4 rx7)

MENU > Modchip (`notes/MENU-NATIVE.md` "Slots") is the front-panel switch
for the XIAO. Its page lists:

- **Remote control**: OK or QUICK grants 30 minutes, or revokes.
- **Phone messages**: `M`/`m` through the service command byte; beacon_run
  still checks TX ownership.
- **Link**: No module, Quiet, 9600 or 153,600.
- **XIAO**: the station IP, "No Wi-Fi", or when the XIAO was last heard.
- **XIAO build**.

rx7 is link4 built with `-DLINK_COMPANION`. Its companion block sits at
`1E7C0` (64 bytes, `target/link_companion.h`, magic `LCB1`).

- Each pass the module publishes passes, grant left, peer age, link state
  and phone, and takes the resident's `request` word: grant passes
  (≤ 240 min) or `FFFFFFFF` to revoke. It then zeroes the word.
- A request left from before the module started is dropped.
- While the page is open (`watch`), the module polls every ~0.5 s, which
  is under SCI4's 1 s idle-off, so 153,600 holds.
- Every ~30 s the module sends `LINK_T_INFO` request (kind 1, seq) in place
  of a poll. The XIAO answers with kind 2, seq, IP and an 8-byte build.
  rx7 accepts the answer on its HELLO path, and an older XIAO ignores the
  request. The service shows the module's data only while `passes` is
  still moving.

The image is exactly full (5,192 bytes). Companion code and the constant
section sit in `LOWTEXT` below the DTC vector. Host model: the rx7 section
of `test_fast.c`.

**RAM map while link4 is loaded** (link-time asserts in `link4.ld`, `link0.c`):

| Range | Owner |
|---|---|
| `1D000–1D00F` | RMOD header |
| `1D010–1D237` | state, DTC record `txrec`, chunk sums |
| `1D238–1D397` | rx7 `LOWTEXT`: companion code and constants (8 bytes spare) |
| `1D3A0–1D3A3` | TXI4 DTC vector (DTCVBR = `1D000`; RXI4 at `1D39C` unused) |
| `1D3A4–1E447` | code; rx7 ends exactly at the `1E448` limit |
| `1E448–1E6DF` | transmit buffer (DTC source) |
| `1E700–1E767` | phone-message mailbox (resident ABI) |
| `1E7C0–1E7FF` | companion block (rx7, `link_companion.h`) |

`tools/link0.py unload` clears the module pointer first, then stops the DTC
(TXI4 routing, ISELR232, DTCST, DTC back in module stop) before SCI4. `status`
prints speed, switches, fallbacks, DTC frames, stalls and the last stall
snapshot, decoding `fast` by the image's layout (size and `_stall` symbol) and
refusing layouts it does not know. The idle checks accept ISELR232/IER1D only
while link4's own vector table is live.

`remote-auth`, `remote-revoke`, the held-press release and P05 release
write at addresses taken from `--image`, so they first require the installed
module to be that exact build: module pointer, header and every allocated
read-only ELF section (code, rodata, DTC vector) read back and compared,
~4 KB and ~10 s at the loader's 32-byte reads. The header and 32-byte tick
signature are identical across link4 rx3, rx4 and rx5, so they cannot
identify a build. A mismatch refuses with zero writes; `unload` still
disables the module but skips the press check.

Host model (`test_fast.c`): the DTC moves at most 17 bytes per pass, keeps
TEND clear while moving, and can lose an activation, start late, stop
mid-frame or stop with one byte left; the test checks the exact wire bytes,
that the CPU never writes TDR while the DTC owns a frame, and that nothing
moves after an abort.

Live so far: three loads stepped up, sent 10, 254 and 38 DTC
frames, and stalled on the lost TXI edge above (the third with the masked
TDR-then-TIE kick); fallback recovered every time. rx5 (TIE first) sent
1,579 frames with no stall or fallback, and the XIAO → MAIN return path ran
24 / 0 invalid at 153,600; after ~82 min, 251,231 frames, 0 stalls, 0
fallbacks, 3,588 / 0 invalid, across one XIAO OTA reboot (MAIN counted
`switches 2`, `fallbacks 0`: why the reboot left no MAIN fallback is not
yet explained). Unverified: dropped frames under APRS traffic.

## Resident link v1 (proposal, not built)

Goal: one MAIN build that carries APRS, display, radio state, remote debug
and key input over SCI4 in both directions, survives power cycles, and makes
every later feature a message type instead of a new transport.

**Transport: SCI4 with the DTC, no CPU interrupts.** The vector table
(`INTB` `FFFFFB80`) and its 22-byte stubs (`FFFFDF27…`) are in the protected
`FFFFBF00+` region, and stock has no SCI4 handler to hook. The DTC is
unused by stock and proven here (link4, and an earlier DTC sampler module): activation needs no IPR, and with
IPR 0 a completion never reaches the CPU. RXI4 (vector 231, DTCER at
`871E7`) uses repeat mode from RDR4 into a ring (256 bytes at most). The foreground tick
reads the ring position written back to the transfer record. TXI4 (232,
`871E8`) uses normal mode from a TX buffer into TDR4. The tick starts the
next block when the count reaches 0. Errors are ORER/FER/PER in SSR4, checked
and cleared each tick, as `dbg_link_poll` does for SCI5. The divisors are
exact because PCLK is 49.152 MHz: BRR 9 gives 153,600 baud (the default)
and BRR 4 gives 307,200. At 153,600 a 240-byte ring holds 15.6 ms of input.

**RAM: claim `1E000–1E7FF` (2 KB) from the module window.** The 1.82
resident RX state uses `1E800–1F7C8`, leaving 56 bytes. DTCVBR must be 4 KB
aligned, so the link owns DTCVBR `1E000`, with its SCI4 entries at
`1E39C/1E3A0`. Modules shrink to `1D000–1DFFF`. link0 (2 KB) and kissrx fit.
Another DTC module must register its vectors in the link's table
instead of moving DTCVBR. This is a new ABI and needs your decision.

**Framing:** v0 unchanged (SLIP, CRC-16/X-25, types below `0x10`), plus
a proposed CAPS exchange for version, capabilities and a baud step-up
from 9600. Keep the existing 09, 0A and 0B assignments. A legacy status
reply cannot establish support for CAPS or a baud change.

| Type | Dir | Payload |
|---|---|---|
| `05` STATE | M→X | Versioned snapshot on change and at 4 Hz: per-band frequency (`670+20*side`), mode, busy, S-meter, TX flag, APRS owner/channel, RUN1 and ARX1 summaries, GPS fix. Field addresses beyond frequency need live mapping first. |
| `06` DBG_REQ | X→M | `seq` + the existing ASCII debug request (`P`, `R`, `W`, `C`). The same dispatcher as SCI5. |
| `07` DBG_RSP | M→X | `seq` + reply. A repeated `seq` returns the cached reply and never re-executes, so side-effect writes keep `dbg.py`'s no-resend rule. |
| `08` KEY | X→M | Synthetic key or dial event through the existing UI input hook |
| `09` HELLO | both | Existing poll, reply and receipt |
| `0A` MSG | both | Existing phone offer and result |
| `0B` INPUT | both | Experimental link3 input offer and result |
| `0C` CAPS | both | Proposed protocol version, capabilities and requested baud |

**Gating.** STATE, display and APRS always flow. DBG_REQ writes or calls and
KEY are refused unless "Remote" is on in MENU > APRS. It defaults off, isn't
saved, and is cleared by power-on. On the XIAO, TCP port 5100 bridges
DBG_REQ/RSP after a token handshake, and `dbg.Port` would accept
`socket://<xiao-address>:5100`, so every existing tool runs over Wi-Fi. MAIN
flashing stays on the DATA jack (stock QUICK updater).

**Same build:** the RX_FAULT fixes (the aprsrx stop and clearing MOD_PTR on
reset) and a resident display/APRS streamer, so link0 retires.

**Order, each step proven before the next:**
1. Measure off-state behavior and CP326 rise time before choosing isolation
   or raising the baud rate. Both directions passed short tests at 9600.
2. Separate high-speed RAM experiment: DTC TX at 153,600 carrying the v0 stream, then
   DTC RX echo. No flash, the same idle checks as link0.
3. STATE field map from live RAM reads (read-only), with a host-side decoder.
4. MAIN 1.83: resident link, DBG over SCI4, Remote gate, the RX_FAULT fixes.
   Install by cable per docs/INSTALL.md.
5. XIAO: TCP debug bridge, STATE panel and controls on the web page.
