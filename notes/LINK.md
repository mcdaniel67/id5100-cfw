# MAIN to XIAO link

The XIAO ESP32-C5 on the MAIN debug pads ([wiring](HARDWARE.md#xiao-esp32-c5-wired-test))
exchanges framed messages with MAIN on SCI4. There is one module, `link4`
(`target/modules/link0/link0.c`), embedded by `--companion`. It grew through
link0 (outbound), link1 (replies), link2 (messages) and link3 (remote input);
those sections below keep the design and bench evidence, but the variants are
no longer built. A resident transport is a separate proposal: [below](#resident-link-v1-proposal-not-built).

## Framing (v0)

SCI4 TxD4 (CP322) to XIAO D7, 8N1 at `LINK_BAUD` (153,600). Both
ends take that one constant from `frames.h`; lower it for long wiring. Frames are SLIP-delimited
(`C0` end, `DB DC`/`DB DD` escapes). Each body is followed by a CRC-16/X-25
over the body, low byte first. Code: `hardware/xiao-kiss/main/frames.h`.

The body type is its first byte.

| Type | Name | Payload |
|---|---|---|
| `01` | AX25 | AX.25 frame without FCS, 16–328 bytes |
| `02` | RUN | `gen`, offset u16 big-endian, 1–48 bytes of the display block |
| `03` | COMMIT | `gen`. Runs since the previous commit form one update |
| `04` | STATS | version, flags, then u32 big-endian `ax_lost ax_sent runs commits refreshes wire_lost` |
| `0E` MEMORIES | from u16, next u16 (`FFFF` = done), then that memory, if any: number u16, bank, channel, Hz u32, name 16 B ([Radio API](#radio-api)) |
| `05` STATE | version 4 (3 from older flash builds, 2 from the all-RAM bench form and older MAIN), screen class, flags, then for A and B: Hz u32, mode byte, busy, signal ADC u16, name 16 B, memory label 6 B, memory number u16. Version 3 adds, per side, working record bytes 4-14, monitor and skip, then TX power (VHF, UHF), scanning and pop-up (layout in `frames.h`). Version 4 adds, per side, the DTCS index and the volume and squelch steps. About 5 a second while remote control is on, half that while the CPU carries the link ([Radio API](#radio-api)) |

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

From the root:

```sh
make -C hardware/xiao-kiss host-check
```

The tests run against the shipped module, at 153,600 and at 9600.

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

## Phone KISS TNC

An APRS app on the phone gets a normal KISS TNC over BLE: received frames go to
it, and the frames it writes (positions, status, messages, ACKs) go on the
air unchanged. Code: `hardware/xiao-kiss/main/phone_kiss.h`, `link0.c`,
`target/link_msg.h`, `target/phone_frame.c`, `beacon_run.c`.

**Switch.** MENU > Modchip > Phone TNC, or `tools/link0.py tnc-on` / `tnc-off`
over the debug cable (runner commands `M` / `m`). Off at every power-up. On
until switched off, DISARM or a fault; there is no timer. It needs an APRS side
with a transmit channel, a saved callsign and no latched fault. The phone, the
XIAO and the module cannot switch it. Off, the module does not poll and MAIN
refuses every frame. Receiving does not depend on it.

**Path.** The XIAO takes KISS data frames on port 0, 17 to 126 bytes without
FCS, and ignores every other command (TXDELAY, frequency). A BLE session change
resets the parser. It holds four frames for at most 60 s, drops a frame that is
already waiting, and answers a poll (every ~2 s) with one offer, paced at about
3.5 ms per byte. With no result it offers the same `req_id` again after 3 s;
after BUSY or RATE it waits 5 s. One frame is in flight at a time, in order.

The module accepts an offer only within 3,000 passes of its own poll, with the
poll sequence echoed, a legal length and a CRC. It never overwrites an offered or
accepted frame in the mailbox (`0x1E700`, `struct link_msg_box`); it answers
BUSY itself. It reports each verdict as a RESULT.

**Resident checks**, every step, reading the mailbox only while `MOD_PTR` is
`0x1D000` with an `RMOD`/`RMU1` header:

1. The TNC is on and the mailbox CRC matches.
2. The frame is AX.25 UI, PID F0, 2 to 10 well-formed addresses, no
   digipeater marked as used, and not third-party traffic (`}`).
3. The source is this station's base call, with any SSID.
4. The runner is idle, with an APRS TX owner and valid settings.
5. At least 5 s since our last transmission; the same frame not accepted in
   the last 10 s; a burst of 5, refilled one per 10 s.

An accepted frame sets `BEACON_MESSAGE` on the single pending opportunity and
passes every existing gate except GPS: band, frequency, voice, carrier on both
bands, clear qualification, coordinator RX stop, re-check at ROUTE, the 1.8 s
burst bound and release. It is staged with `manual_policy` 2, which only
`aprs_dynamic_begin_fresh` (the runner) accepts; the RAM-module API refuses it.

**Outcomes.** SENT or FAILED (cancelled, interrupted, faulted). The radio never
retries. A queued frame is cancelled by switching off, DISARM, unload, a mailbox
overwrite, an owner or band change, or a fault; a fault also switches the TNC
off. APRSdroid's `BLE OK` only means the XIAO took the bytes: `/api/status`
(`phone_kiss`) and the serial log show what happened next.

**With the radio's own beacon.** Independent: with AUTO on, both beacon. Each
phone frame restarts AUTO's interval. Let one of them send positions.

**BLE.** Writes need no pairing. One client connects at a time, so a connected
phone holds the slot; with none connected, a nearby device could send frames under
this station's call while the TNC is on.

**State.** `0x1C4C0`, magic `MSG2` (`MSG1` had a 30-minute expiry), checked in
`layout.h`. The mailbox is checked against the `update-entry` budget
`0x1E400-0x1E5FF` and the window end. `link0.py unload` invalidates it before
clearing the module pointer.

**Tests** (host only): `target/test_phone_frame.c` (frames decoded back from
NRZI), `target/service/test_msgtx.c` and `tests/test_message_lifecycle.c`
(runner, mocked RF, the real TGI3A ISR), `hardware/xiao-kiss/test_kiss.c` (KISS to
mailbox and results back).

**Live, TNC off, no RF:** `tools/ble_kiss.py` stood in for the phone from a
Linux PC. Three frames went phone, XIAO, module, mailbox and were each refused
`unauthorized`; nothing keyed. With APRS receiving on A, off-air packets arrived
over BLE with their digipeater paths, escaped bytes included in a planted frame.

**Open, on hardware:** a frame of each kind on a dummy load decoded by Dire Wolf,
an ACK round trip with a second station, PTT and switch-off cancellation.

## Boot-loaded link

**`--companion` embeds link4.** The image
may run to `0x1E448` (link4's transmit buffer); the loader clears the rest
of the window, copies and verifies, sets PROBE and publishes the pointer.
`embed_link.py` and `audit_integrated.py` refuse an image whose
`_remote_grant`, `_rin` or `_link_mode` bytes are nonzero, so remote input
starts off until `tools/link0.py remote-auth`; the audit also checks the
TXI4 DTC vector. The text below describes the original link2 autoload; the
loader contract is unchanged.

The optional `--companion` profile packages the matching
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
climbing, nothing on the wire. It now opens the port from clean registers whenever
the clock is stopped and P04/P05 are not driven. A running clock or driven pin
is still left alone. Host-tested.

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
classes below `0x20`; while screen `1D` is up (the APRS and Modchip pages) only MENU `01`, because QUICK and touches there can arm the beacon or the phone TNC. Unverified: HOME on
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

## Radio API

One text request, one JSON reply (`hardware/xiao-kiss/main/radio_api.h`). The
web page's Radio tab and Bluetooth run the same function, so a client written
against one works on the other.

- **Web:** `GET /api/radio` is `status`. `POST /api/radio` takes the request as
  its body and needs an `X-Radio` header, which keeps other web sites out.
- **Bluetooth:** KISS command `06`, request as the body, reply in a command
  `06` frame. Any other `06` body (APRSdroid sends a binary frequency) is ignored.

| Request | Effect |
|---|---|
| `status` | Both sides, main side, TX, APRS, and the last action's result |
| `dial <a\|b> <n>` | Turn that knob `n` clicks, -20 to 20. In memory mode only 1 or -1 |
| `main <a\|b>` | Make that side MAIN. Home screen only |
| `tune <a\|b> <hz>` | VFO to that frequency, leaving memory mode if needed |
| `memory <a\|b> <m>` | Memory number 0-999, or a bank channel like `A73` |
| `mode <a\|b> <vfo\|memory>` | VFO, or memory mode as last used |
| `memories <n>` | Programmed memories from number `n` on, a page at a time |
| `memories reload` | Read them from the radio again |
| `keys` | The Home screen's soft-key bar: page name and keys in slots 2-6 |
| `press <label>` | Press that key if it is on the bar; `press F` turns the page |
| `power <a\|b> <low\|mid\|high>` | TX power. Stock keeps it per VHF/UHF, not per side |
| `duplex <a\|b> <off\|minus\|plus>` | VFO, memory or call mode; temporary on a memory |
| `tone <a\|b> <off\|tone\|tsql\|dtcs>` | The same, FM and FM-N only |
| `skip <a\|b> <off\|skip\|pskip>` | Memory mode. **The radio stores it** |
| `scan <a\|b> <on\|off>` | Start a scan of the kind last chosen on that side, or stop it |
| `back` | Leave a pop-up or another screen without choosing |
| `monitor <a\|b> <on\|off>` | Open or close the squelch |
| `volume <a/b> <0-32>`, `squelch <a/b> <0-32>` | Set the side’s knob level |
| `oper <a/b> <fm/fm-n/am/am-n>` | Select an operating mode supported at the tuned frequency |
| `tonevalue <a/b> <tone/tsql> <Hz>`, `tonevalue <a/b> dtcs <code>` | Select a CTCSS frequency or DTCS code |
| `step <a/b> <kHz/auto>` | VFO tuning step: 5, 6.25, 10, 12.5, 15, 20, 25, 30 or 50 (no 5, 6.25 or 15 above 550 MHz); 8.33, 25 or `auto` on the air band |
| `settings reload`, `settings <n>` | Refresh the menu snapshot, then read pages from index n through the final null cursor |
| `set <id> <value>` | Change a menu setting: its stored option index. Only those with a fourth field in `/settings.json`. **The radio stores it** |
| `channel <n>` | One memory whole (0–999), with an `etag`. Answers `pending` first; ask again. An empty one has `empty: 1` |
| `write <n> <etag> <hz> <mode> <duplex> <offset hz> <tone> <value or -> <A00 or -> <skip> <name>` | Store a memory, read within the last ten minutes. The name is the rest of the line, up to 16 characters. **The radio stores it** |
| `clear <n> <etag>` | Erase a memory. Refused while either side shows it. **The radio stores it** |

```json
{"v":1,"ok":1,"remote":1,"last":{"id":3,"result":"applied"},"age_ms":90,"main":"b","tx":0,
 "aprs":{"on":0,"side":"a","beacon":0},
 "a":{"hz":144390000,"mode":"vfo","name":"","memory":"","channel":null,"busy":0,"signal_raw":438},
 "b":{"hz":442625000,"mode":"memory","name":"N0CALL","memory":"A73","channel":89,"busy":0,"signal_raw":236}}
```

With `remote` 0 only `v`, `ok`, `remote` and `last` are present. An accepted
action answers `{"v":1,"ok":1,"id":N}`, or id 0 when there was nothing to do.
It is done when `status` shows `last.id` = N; `result` is then `applied`,
`busy`, `refused` or `remote_off`. Refused at once: `{"v":1,"ok":0,"error":E}`
with `bad_request`, `remote_off`, `busy` (an action is still under way),
`one_step_only`, `not_home`, `old_firmware` (MAIN lacks it) or `aprs_side` (see below). Clients must ignore keys they do not know; `v`
changes only when an existing key changes meaning.

There is no transmit request. MAIN itself checks the MENU > Modchip > Remote
control grant for every action.

While APRS runs on a side, that side reports `mode` `aprs` with the APRS channel
as its `name`, whatever VFO or memory it started from. `dial` steps the APRS
channel; `power`, `volume` and `squelch` still work, and everything else for
that side answers `aprs_side`. Other `mode` values are `vfo`, `memory` and `other`.

With STATE version 4 each side also has `oper`, `volume`, `squelch` and `dtcs`.
`write` and `clear` answer at once and then run as a series of requests; `status` carries
`edit: {channel, state}` with `working`, then `applied`, `refused`, `busy`, `no_answer` or
`remote_off`. MAIN collects the pieces in its own RAM, compares a CRC over all of them and
a CRC of the memory as it was read, checks each field, and only then calls stock's own
load and store routines (`FFF27D37`, `FFF274DF`), so a memory changed at the radio
meanwhile is not overwritten. It then reads the record back and answers `refused` if it
differs. A DV memory can be edited but none can be made. Other actions answer `busy`
while the series runs. Storing, editing and clearing were
checked on a radio, with every other memory unchanged.

Names and options for the `settings` values are served at `/settings.json`:
groups of `[id, label, options or a number format, highest value]`, the last only
where `set` may change it. MAIN keeps its own list (`radio_setting_editable`):
display, sound, speech, units and scan timers, nothing about transmitting, PTT,
keys, GPS or Bluetooth. Scan settings (6–9) are kept per side; read and `set` use
the MAIN side's, like the menu.

With STATE version 3 each side also has `power`, `duplex`, `offset_hz`, `tone`,
`tone_hz` (tone and tsql), `skip` (memory mode), `step` (VFO mode) and `monitor`, and the reply has
a top-level `scan`: 0, `"a"`, `"b"`, or 1 for both. A key is absent when unknown.

**Soft keys.** `keys` answers
`{"v":1,"ok":1,"page":"F-3","keys":[{"label":"DUP","slot":2,"press":1},...]}`,
blank slots omitted. Only V/M, CALL, SCAN, MONI, SKIP, LOW, GPS, DUP, TONE,
REC, SCOPE, APRS and the page key F can be pressed. Other keys have `"press":0`
and `"why"`: `writes_memory` for MW, `tx` for DTMF, VOICE and T-CALL,
else `blocked`. `press` errors are `tx_key`, `blocked`,
`writes_memory`, `not_shown`, `not_home` (also when a pop-up or entry screen is
open) and `busy` (also within 0.5 s of the last key, while the mirrored bar may
be old). MAIN's module checks the same thing again: a touch on a soft-key
position (classes 1-4, codes `13`-`17`) is refused unless stock's own label
routine `FFF39B15` names an allowed key there, so mirrored-screen taps are
covered too. Taps on other screen classes are not filtered. V/M, CALL, MONI
and REC act at once (static). Seen live: SCAN (its list, with a memory shown),
SKIP, DUP, TONE and SCOPE open a pop-up; LOW and GPS open an entry screen.
`back` leaves either without choosing: touch `01 77`, the pop-up's arrow, or
MENU. On Home it does nothing (id 0).

`dial` adds to the head's click counter
([APRS-DIAL](APRS-DIAL.md)), so stock applies its own guards and saves the new
position as for a real knob. The module refuses while transmitting and until
stock has taken the previous clicks. `tune`, `memory` and `mode` go through
the companion block to resident code (`target/radio_set.c`), which calls the
stock keypad-entry routines ([APRS-DIAL](APRS-DIAL.md)). It answers `refused`
for a frequency the receiver does not cover or that is on neither a 5 nor a
6.25 kHz step, and for an empty memory. It answers `busy` off the Home screen,
while transmitting and during a scan. `channel` is the memory number behind
the label. `name` and `memory` are the head's display
text. `signal_raw` is an uncalibrated 10-bit ADC reading, not an S-meter.

`memories` answers
`{"v":1,"ok":1,"memories":[{"channel":89,"memory":"A73","hz":442625000,"name":"N0CALL"}],"next":91}`.
Ask again from `next` until it is null. An empty page with a `next` means the
radio is still sending: wait about 150 ms. The first request makes the
resident read the stored records with the stock EEPROM read routine
(`FFF1F08C`, reads only, one record per main-loop pass) and send each in a
`0E` frame, handed to the module at `1E6E0`. The XIAO keeps them until
`reload` or its next restart, so memories edited on the radio need a `reload`.
`truncated` 1 means the XIAO ran out of room.

`mode` is `vfo`, `memory` or `other` (call, DR and weather are not told apart).

**Live over HTTP, RAM module, no RF:** each request on both sides was applied in
0.09 to 0.20 s and undone, status was at most 0.22 s old, and requests were
refused before the grant and after it was revoked. Over Bluetooth
(`tools/ble_kiss.py --radio`) the same requests worked in 0.13 to 0.21 s.

## link4 (RAM) · DTC transmit at 153,600

MAIN sends through the DTC instead of one byte per pass. Host test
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
ISELR232, IR232, DTCST), and quiesces TXI4 and the DTC. The CPU then sends
one byte per pass (~1.1 KB/s) at the same rate, and MAIN tries the DTC again
after ~60 s. The same happens while the DTC runs for anyone else.
It never edits a descriptor the DTC may still own. XIAO → MAIN stays
foreground-polled, so the XIAO keeps its 2.5 ms byte gap.

**One rate, no negotiation.** Earlier link4 builds started at 9600 and offered
153,600; the offers sometimes went unanswered and left the link slow. Both
ends now open at `LINK_BAUD`, so MAIN and the XIAO must be updated together:
mixed old and new builds do not hear each other. MAIN resends the whole screen
each time SCI4 starts; an XIAO that restarts mid-session is filled in by the
background refresh (~2.5 s). Type `0C` carried the offer and stays reserved.

**Remote grant (rx6).** Stats `flags` bit1 is set while remote control is
granted; when the grant ends (expiry or `remote-revoke`) MAIN sends one more
stats frame with it clear, then quiet mode stops. The XIAO reports
`remote.granted` and the page says "remote control expired" only after it
saw a grant, so older modules (never bit1) show nothing. Remote polls run
every 57 passes (~50 ms) with the DTC and never while a reply is arriving;
25 ms would replace the challenge before the XIAO's ~31 ms modelled
turnaround (`test_fast.c`). `remote-auth --minutes N` (1..240) sets the
length in passes (~1130/s), so it is approximate.

**Display.** No shadow: a 32-bit Fletcher-style sum per 48-byte chunk (23
chunks, 92 bytes). A changed chunk goes out whole; the background refresh
repairs a sum collision.

## Modchip menu (link4 rx7)

MENU > Modchip (`notes/MENU-NATIVE.md` "Slots") is the front-panel switch
for the XIAO. Its page lists:

- **Remote control**: OK or QUICK steps Off, 30 min, Always. Always is stored in the
  settings record (byte 91) once AUTO is disarmed, so it also holds after power-off; the
  resident tops the grant up. Only this page sets or clears it. `remote-revoke` over the
  cable cannot outlast it.
- **Phone TNC**: On, Off, or "Start APRS" when no APRS side can transmit;
  `M`/`m` through the service command byte ([above](#phone-kiss-tnc)).
- **Link**: No module, Quiet or Active (SCI4 running).
- **XIAO**: the station IP, "No Wi-Fi", or when the XIAO was last heard.
- **XIAO build**.

The module and the page share a companion block at
`1E7C0` (64 bytes, `target/link_companion.h`, magic `LCB1`).

- Each pass the module publishes passes, grant left, peer age, link state
  and phone, and takes the resident's `request` word: grant passes
  (≤ 240 min) or `FFFFFFFF` to revoke. It then zeroes the word.
- A request left from before the module started is dropped.
- While the page is open (`watch`), the module polls every ~0.5 s, which
  is under SCI4's 1 s idle-off, so the link stays up.
- Every ~30 s the module sends `LINK_T_INFO` request (kind 1, seq) in place
  of a poll. The XIAO answers with kind 2, seq, IP and an 8-byte build.
  rx7 accepts the answer on its HELLO path, and an older XIAO ignores the
  request. The service shows the module's data only while `passes` is
  still moving.

**Two forms of link4, one source.** Companion builds ship `link4flash`
(`link4flash.ld`): the code runs from MAIN flash at `FFFCDD40` (`.linkcode` in
`integrated.ld`), and RAM holds only the header, state, a 24-byte entry and
the DTC vector, up to `1D3A4`. The entry compares a tag built from the sources
and flags with the one in flash and does nothing on a mismatch, so a RAM image
from another build cannot run foreign code. `link4.bin` (`link4.ld`) is the
all-RAM form for bench loading without a flash; it must fit below `1E448` and
is nearly full, with companion code in `LOWTEXT` below the DTC vector. Host model: the rx7 section
of `test_fast.c`.

**RAM map while link4 is loaded** (link-time asserts in `link4.ld`, `link0.c`):

| Range | Owner |
|---|---|
| `1D000–1D00F` | RMOD header |
| `1D010–1D23B` | state, DTC record `txrec`, chunk sums |
| `1D23C–1D39F` | `link4flash`: its RAM entry. All-RAM form: `LOWTEXT` companion code |
| `1D3A0–1D3A3` | TXI4 DTC vector (DTCVBR = `1D000`; RXI4 at `1D39C` unused) |
| `1D3A4–1E447` | free with `link4flash`; code in the all-RAM form |
| `1E448–1E6DF` | transmit buffer (DTC source) |
| `1E6E0–1E6FF` | stored memory on its way out (`target/radio_set.c`) |
| `1E700–1E789` | phone frame mailbox (resident ABI) |
| `1E7C0–1E7FF` | companion block (rx7, `link_companion.h`) |

`tools/link0.py unload` clears the module pointer first, then stops the DTC
(TXI4 routing, ISELR232, DTCST, DTC back in module stop) before SCI4. `status`
prints the baud rate, who is sending (DTC or CPU), DTC frames, stalls and the
last stall snapshot. It does not decode link4 builds that still negotiated. The idle checks accept ISELR232/IER1D only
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

Live so far, all on builds that still stepped up from 9600: three loads stepped up, sent 10, 254 and 38 DTC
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
| `05` STATE | M→X | Built: see [Radio API](#radio-api) |
| `06` DBG_REQ | X→M | `seq` + the existing ASCII debug request (`P`, `R`, `W`, `C`). The same dispatcher as SCI5. |
| `07` DBG_RSP | M→X | `seq` + reply. A repeated `seq` returns the cached reply and never re-executes, so side-effect writes keep `dbg.py`'s no-resend rule. |
| `08` KEY | X→M | Synthetic key or dial event through the existing UI input hook |
| `09` HELLO | both | Existing poll, reply and receipt |
| `0A` MSG | both | Existing phone offer and result |
| `0B` INPUT | both | Experimental link3 input offer and result |
| `0C` CAPS | both | Proposed protocol version, capabilities and requested baud |
| `11` BURST | M→X | Built: a piece of an AIS recording (`frames.h`, [AIS](APRS-RADAR.md#ais-ships)) |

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
